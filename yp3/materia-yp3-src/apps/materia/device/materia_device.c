#include "config.h"
#include "materia_device.h"
#include "../include/yp3_input.h"
#include "../include/yp3_damage.h"
#include "perf.h"
#include "audio.h"
#include "bluetooth.h"
#include "bluetooth_policy.h"
#include "misc.h"
#include "backlight.h"
#include "button.h"
#include "file.h"
#include "eq.h"
#include "system.h"
#include "kernel.h"
#include "pcmbuf.h"
#include "lcd.h"
#include "metadata.h"
#include "playlist.h"
#include "powermgmt.h"
#include "settings.h"
#include "sound.h"
#include "usb.h"
#include <stdio.h>
#include <string.h>
#include "strlcpy.h"

#if LCD_WIDTH != YP3_LCD_WIDTH || LCD_HEIGHT != YP3_LCD_HEIGHT || LCD_PIXELFORMAT != RGB565SWAPPED
#error Unexpected Materia LCD layout
#endif

#define SETTINGS_PATH "/.rockbox/materia.cfg"
#define TEMP_SETTINGS_PATH "/.rockbox/materia.cfg.new"

extern struct frame_buffer_t lcd_framebuffer_default;
static Yp3App app;
static InputState input;
static int keys;
static long started_at;
static int loaded_index = -1;
static bool observed_audio;
static bool settings_pending;
static long last_input_tick;
static long next_frame, next_progress, next_battery;
static Yp3Damage damage;
static Yp3View displayed;
static bool pcm_critical;
static int visual_position;
#include "perf.inc"

struct KeyMap {
    int mask;
    Yp3Button key;
};
static const struct KeyMap key_map[] = {
    {BUTTON_UP, YP3_BUTTON_UP}, {BUTTON_DOWN, YP3_BUTTON_DOWN},
    {BUTTON_LEFT, YP3_BUTTON_LEFT}, {BUTTON_RIGHT, YP3_BUTTON_RIGHT},
    {BUTTON_SELECT, YP3_BUTTON_CENTER},
};

void materia_usb_wait(intptr_t seqnum)
{
    usb_acknowledge(SYS_USB_CONNECTED_ACK, seqnum);
    while (button_get(true) != SYS_USB_DISCONNECTED)
        ;
}

void yp3_album_art_clear(Yp3AlbumArt *art)
{
    memset(art, 0, sizeof(*art));
}

/* The shared renderer uses its original placeholder when decoding is unavailable. */
int yp3_album_art_load_for_track(Yp3AlbumArt *art, const char *path)
{
    yp3_album_art_clear(art);
    strlcpy(art->source_path, path, sizeof(art->source_path));
    return -1;
}

static void present(Yp3Rect region, bool full)
{
#ifdef MATERIA_PERF
    uint32_t before = materia_perf_start();
#endif
    materia_lcd_lock();
    if (full)
        yp3_app_render(&app);
    else
        yp3_app_render_region(&app, region);
    materia_lcd_unlock();
#ifdef MATERIA_PERF
    uint32_t composed = perf_us();
#endif
    if (full)
        lcd_update();
    else {
        /* Partial transfer: align x/width to even pixels (DMA byte
         * count must be a multiple of 4). Was full-width every slice. */
        int x = region.x & ~1;
        int w = (region.x + region.w + 1) & ~1;
        w -= x;
        if (x + w > YP3_LCD_WIDTH) w = YP3_LCD_WIDTH - x;
        lcd_update_rect(x, region.y, w, region.h);
    }
#ifdef MATERIA_PERF
    if (before)
        materia_perf_composed(composed - (before & ~1u), full);
#endif
}

static void render_pending(bool playing, bool low)
{
    Yp3Rect region;
    if (!yp3_damage_take(&damage, &region, playing ? (low ? 6 : 12) : YP3_LCD_HEIGHT))
        return;
    int position = app.player.position_ms;
    app.player.position_ms = visual_position;
    present(region, false);
    app.player.position_ms = position;
    /* YP3 threads are cooperative. Give the codec a scheduling point
       even when a DMA transfer completed without blocking. */
    if (playing)
        yield();
}


/* ---- Real Bluetooth bridge -------------------------------------------
 * Materia UI owns only the screen; the Rockbox stack (firmware/bluetooth
 * + apps/bluetooth_policy.c) owns power/scan/pair/connect/routing.
 * Poll at 2 Hz on the BT screen, 0.5 Hz elsewhere: cheap list copies,
 * no heap, and scan/connect run in the stack thread so decode is not
 * blocked by UI. Requests from app.c are executed here (UI thread). */
static struct bt_device bt_list[8];
static int bt_list_count;
static long next_bt_poll;

static bool bt_addr_eq(const bt_addr_t *a, const bt_addr_t *b)
{
    return !memcmp(a, b, sizeof(*a));
}

static void bt_sync(void)
{
    enum bt_status st = bt_status();
    struct bt_device connected;
    bool have_connected = st != BT_STATUS_OFF &&
                          bt_connected_device(&connected);
    struct bt_device paired[8], found[8];
    int np = st == BT_STATUS_OFF ? 0 : bt_paired_devices(paired, 8);
    int nf = st == BT_STATUS_OFF ? 0 : bt_scan_results(found, 8);
    bt_list_count = 0;
    /* Paired first, then newly discovered (dedup by address). */
    for (int i = 0; i < np && bt_list_count < 8; i++) {
        bt_list[bt_list_count] = paired[i];
        app.bluetooth_devices[bt_list_count].state = 1;
        bt_list_count++;
    }
    for (int i = 0; i < nf && bt_list_count < 8; i++) {
        bool dup = false;
        for (int j = 0; j < bt_list_count; j++)
            dup |= bt_addr_eq(&found[i].addr, &bt_list[j].addr);
        if (!dup) {
            bt_list[bt_list_count] = found[i];
            app.bluetooth_devices[bt_list_count].state = 0;
            bt_list_count++;
        }
    }
    app.bluetooth_real = true;
    app.bluetooth_enabled = st != BT_STATUS_OFF;
    app.bluetooth_scanning = st != BT_STATUS_OFF && bt_scanning();
    app.bluetooth_connected = st >= BT_STATUS_CONNECTED;
    app.bluetooth_connected_device = -1;
    app.bluetooth_device_count = bt_list_count;
    app.bluetooth_battery = bt_battery();
    for (int i = 0; i < bt_list_count; i++) {
        if (have_connected && bt_addr_eq(&bt_list[i].addr, &connected.addr)) {
            app.bluetooth_devices[i].state = 2;
            app.bluetooth_connected_device = i;
            if (!bt_list[i].name[0] && connected.name[0])
                strlcpy(bt_list[i].name, connected.name,
                        sizeof(bt_list[i].name));
        }
        if (bt_list[i].name[0])
            strlcpy(app.bluetooth_devices[i].name, bt_list[i].name,
                    sizeof(app.bluetooth_devices[i].name));
        else
            bt_addr_format(&bt_list[i].addr, app.bluetooth_devices[i].name);
        bt_addr_format(&bt_list[i].addr, app.bluetooth_devices[i].addr);
    }
    char code[BT_CODE_MAX];
    if (st == BT_STATUS_OFF)
        strlcpy(app.bluetooth_status, "BLUETOOTH OFF",
                sizeof(app.bluetooth_status));
    else if (bt_pairing_code(code))
        snprintf(app.bluetooth_status, sizeof(app.bluetooth_status),
                 "TYPE %s + ENTER", code);
    else if (st == BT_STATUS_STREAMING)
        strlcpy(app.bluetooth_status, "A2DP STREAMING",
                sizeof(app.bluetooth_status));
    else if (st == BT_STATUS_CONNECTED)
        strlcpy(app.bluetooth_status, "CONNECTED",
                sizeof(app.bluetooth_status));
    else if (have_connected)
        strlcpy(app.bluetooth_status, "CONNECTING...",
                sizeof(app.bluetooth_status));
    else if (app.bluetooth_scanning)
        strlcpy(app.bluetooth_status, "SEARCHING...",
                sizeof(app.bluetooth_status));
    else if (app.bluetooth_battery >= 0)
        snprintf(app.bluetooth_status, sizeof(app.bluetooth_status),
                 "SELECT DEVICE  BAT %d%%", app.bluetooth_battery);
    else
        strlcpy(app.bluetooth_status, "SELECT DEVICE",
                sizeof(app.bluetooth_status));
}

static void bt_execute_request(void)
{
    int req = app.bluetooth_request;
    int dev = app.bluetooth_request_device;
    if (!req)
        return;
    app.bluetooth_request = 0;
    switch (req) {
    case 1: /* power: policy handles routing + autoconnect + setting */
        if (!bluetooth_set_power(bt_status() == BT_STATUS_OFF))
            strlcpy(app.bluetooth_status, "BT UNAVAILABLE",
                    sizeof(app.bluetooth_status));
        settings_save();
        break;
    case 2: /* scan toggle: inquiry runs in stack thread (~10 s) */
        bt_scan(!bt_scanning());
        break;
    case 3: /* connect/pair (Just Works / PIN 0000 / keyboard code) */
        if (dev >= 0 && dev < bt_list_count) {
            if (bt_scanning())
                bt_scan(false);
            bt_connect(&bt_list[dev].addr);
        }
        break;
    case 4:
        bt_disconnect();
        break;
    case 5: /* forget paired device */
        if (dev >= 0 && dev < bt_list_count)
            bt_forget(&bt_list[dev].addr);
        break;
    }
    bt_sync();
    app.dirty = true;
    next_bt_poll = current_tick + HZ / 2;
}

static void save_settings(void)
{
    if (!settings_pending || !battery_level_safe())
        return;
    if (yp3_app_save_config(&app, TEMP_SETTINGS_PATH) == 0 &&
        rename(TEMP_SETTINGS_PATH, SETTINGS_PATH) == 0)
        settings_pending = false;
}

static void load_volume(void)
{
    int min = sound_min(SOUND_VOLUME);
    int max = sound_max(SOUND_VOLUME);
    sound_set(SOUND_VOLUME, min + (max - min) * app.player.volume / 100);
}

static void apply_equalizer(void)
{
    static const int frequencies[YP3_EQ_BANDS] = {60, 250, 1000, 4000, 12000};
    bool enabled = false;
    for (int band = 0; band < YP3_EQ_BANDS; ++band) {
        int index = band == YP3_EQ_BANDS - 1 ? EQ_NUM_BANDS - 1 : band;
        struct eq_band_setting settings = {
            .type = band == 0 ? EQ_FILTER_LOW_SHELF :
                    band == YP3_EQ_BANDS - 1 ? EQ_FILTER_HIGH_SHELF : EQ_FILTER_PEAK,
            .cutoff = frequencies[band], .q = 10,
            .gain = app.player.eq[band] * 10,
        };
        dsp_set_eq_coefs(index, &settings);
        enabled |= settings.gain != 0;
    }
    dsp_eq_enable(enabled);
}

/* The UI publishes one aligned setting word. Only the codec thread
 * modifies the effect history, even while the UI changes modes. */
static volatile uint32_t audio_effect = 70u;
static Yp3Dsp audio_effect_state;
static bool audio_effect_initialized;

static void update_audio_effect(void)
{
    audio_effect = ((uint32_t)app.dsp.mode << 8) | (uint32_t)app.dsp.intensity;
}

void materia_process_audio(int16_t *pcm, int frames)
{
    uint32_t effect = audio_effect;
    if (!audio_effect_initialized) {
        yp3_dsp_init(&audio_effect_state);
        audio_effect_initialized = true;
    }
    yp3_dsp_set_mode(&audio_effect_state, (Yp3SoundMode)(effect >> 8), effect & 0xffu);
    if (audio_effect_state.mode != YP3_SOUND_NORMAL || audio_effect_state.crossfade)
        yp3_dsp_process(&audio_effect_state, pcm, frames, 2);
}

static void release_media(void)
{
    playlist_shutdown();
    materia_catalog_close();
    app.player.playing = false;
    app.player.position_ms = 0;
    loaded_index = -1;
}

static bool start_track(void)
{
    Yp3Player *player = &app.player;
    const Yp3Track *track = yp3_player_current_track(player);
    audio_stop();
    loaded_index = -1;
    if (!track || !track->path[0] || playlist_create(NULL, NULL) < 0 ||
        playlist_insert_track(NULL, track->path, PLAYLIST_INSERT_LAST, false, true) < 0) {
        player->playing = false;
        return false;
    }
    playlist_start(0, player->position_ms, 0);
    if (!player->playing)
        audio_pause();
    loaded_index = player->current;
    observed_audio = false;
    started_at = current_tick;
    return true;
}

static void seek_track(void)
{
    audio_pre_ff_rewind();
    audio_ff_rewind(app.player.position_ms);
}

/* Playback owns the timebase. Materia owns order, repeat and displayed state. */
static void poll_playback(void)
{
    Yp3Player *player = &app.player;
    if (loaded_index < 0)
        return;
    if (audio_status() & AUDIO_STATUS_PLAY) {
        struct mp3entry *info = audio_current_track();
        if (!info)
            return;
        observed_audio = true;
        player->position_ms = info->elapsed;
        const Yp3Track *track = yp3_player_current_track(player);
        if (player->playing && player->repeat == YP3_REPEAT_BGMORE && track &&
            track->loop_start_ms >= 0 && track->loop_end_ms > track->loop_start_ms &&
            player->position_ms >= track->loop_end_ms) {
            player->position_ms = track->loop_start_ms;
            seek_track();
        }
        return;
    }
    if (!observed_audio && !TIME_AFTER(current_tick, started_at + 4 * HZ))
        return;
    loaded_index = -1;
    if (player->playing && observed_audio) {
        yp3_player_next(player, true);
        if (player->playing)
            start_track();
    } else {
        player->playing = false;
    }
    app.dirty = true;
}

static void apply_materia_input(Yp3Player before, int previous_backlight)
{
    Yp3Player *player = &app.player;
    if (before.volume != player->volume)
        load_volume();
    if (memcmp(before.eq, player->eq, sizeof(before.eq)))
        apply_equalizer();
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    if (previous_backlight != app.backlight_level) {
        int range = MAX_BRIGHTNESS_SETTING - MIN_BRIGHTNESS_SETTING;
        backlight_set_brightness(MIN_BRIGHTNESS_SETTING + range * app.backlight_level / 10);
    }
#else
    (void)previous_backlight;
#endif
    if (player->current < 0)
        return;
    if (player->current != before.current) {
        if (player->playing || loaded_index >= 0)
            start_track();
    } else if (loaded_index >= 0) {
        if (!player->playing && before.playing && player->position_ms == 0 &&
            before.position_ms != 0) {
            audio_stop();
            loaded_index = -1;
        } else {
            if (before.position_ms != player->position_ms)
                seek_track();
            if (before.playing != player->playing) {
                if (player->playing)
                    audio_resume();
                else
                    audio_pause();
            }
        }
    } else if (player->playing) {
        start_track();
    }
}

static void dispatch_keys(long event, long long milliseconds)
{
    if ((event & SYS_EVENT) || !event || (event & BUTTON_REPEAT))
        return;
    int changed = event & BUTTON_MAIN;
    int next = (event & BUTTON_REL) ? keys & ~changed : changed;
    /* Give chord detection both press edges before any release. */
    for (unsigned i = 0; i < sizeof(key_map) / sizeof(key_map[0]); ++i)
        if ((next & key_map[i].mask) && !(keys & key_map[i].mask))
            yp3_input_press(&app, &input, key_map[i].key, milliseconds);
    for (unsigned i = 0; i < sizeof(key_map) / sizeof(key_map[0]); ++i)
        if (!(next & key_map[i].mask) && (keys & key_map[i].mask))
            yp3_input_release(&app, &input, key_map[i].key, milliseconds);
    if (next != keys) {
        last_input_tick = current_tick;
        settings_pending = true;
        reset_poweroff_timer();
    }
    keys = next;
}

void materia_run(void)
{
    yp3_app_init(&app);
    app.fb.px = lcd_framebuffer_default.fb_ptr;
    app.player.external_playback_clock = true;
    materia_embedded_sprite(&app.sprite);
    app.sprite_loaded = true;
    present((Yp3Rect){0}, true);
    usb_start_monitoring();
    if (usb_detect() == USB_INSERTED) {
        /* Give Rockslop's first boot a chance to sync before scanning music. */
        long deadline = current_tick + 2 * HZ;
        while (TIME_BEFORE(current_tick, deadline)) {
            long event = button_get_w_tmo(HZ / 10);
            if (event == SYS_USB_CONNECTED) {
                materia_usb_wait(button_get_data());
                break;
            }
        }
    }

#ifdef MATERIA_PERF
    materia_perf_read_config();
#endif
    materia_catalog_open(&app.player);
    yp3_app_load_config(&app, SETTINGS_PATH);
    load_volume();
    apply_equalizer();
    update_audio_effect();
    bt_sync();
    app.dirty = true;
    unsigned long last_tick = current_tick;
    long long milliseconds = 0;

    while (true) {
        long event = button_get_w_tmo(1);
        unsigned long now = current_tick;
        unsigned long elapsed = now - last_tick;
        last_tick = now;
        if (event == SYS_USB_CONNECTED) {
            audio_stop();
            save_settings();
#ifdef MATERIA_PERF
            materia_perf_sample(false, 0, 0);
            materia_perf_save();
#endif
            release_media();
            materia_usb_wait(button_get_data());
            /* Reload files and configuration cleanly from the host-updated card. */
            system_reboot();
        }
        if (event == SYS_POWEROFF || event == SYS_REBOOT) {
            audio_stop();
            save_settings();
#ifdef MATERIA_PERF
            materia_perf_sample(false, 0, 0);
            materia_perf_save();
#endif
            release_media();
            shutdown_hw(event == SYS_REBOOT ? SHUTDOWN_REBOOT : SHUTDOWN_POWER_OFF);
        }
        if (event == SYS_BT_AUDIO_CONNECTED ||
            event == SYS_BT_AUDIO_DISCONNECTED ||
            event == SYS_BT_VOLUME || event == SYS_BT_PLAY) {
            /* Route audio / AVRCP volume+play exactly as stock UI does.
             * Without this the stack reposts audio events every 2 s and
             * playback never moves to the headset. */
            default_event_handler(event);
            bt_sync();
            app.dirty = true;
        }
        poll_playback();
        Yp3Player before = app.player;
        int previous_backlight = app.backlight_level;
        milliseconds += (long long)elapsed * 1000 / HZ;
        app.dirty = false;
        dispatch_keys(event, milliseconds);
        yp3_input_tick(&app, &input, milliseconds);
        bool input_changed = app.dirty;
        apply_materia_input(before, previous_backlight);
        bt_execute_request();
        if (TIME_AFTER(now, next_bt_poll - 1)) {
            next_bt_poll = now + (app.screen == YP3_SCREEN_BLUETOOTH ?
                                  HZ / 2 : 2 * HZ);
            bt_sync();
            if (app.screen == YP3_SCREEN_BLUETOOTH)
                app.dirty = true;
        }
        update_audio_effect();

        if (TIME_AFTER(now, next_battery - 1)) {
            next_battery = now + 5 * HZ;
            int charge = battery_level();
            if (charge >= 0)
                app.player.battery = charge;
        }

        bool playing = app.player.playing;
        unsigned int fill = playing ? pcmbuf_used_descs() : 0;
        unsigned int capacity = playing ? pcmbuf_descs() : 0;
        bool low = playing && (pcmbuf_is_lowdata() || !observed_audio);
        if (!playing || !capacity || fill * 2u >= capacity)
            pcm_critical = false;
        else if (fill * 4u <= capacity)
            pcm_critical = true;

        bool animate = !pcm_critical;
        bool use_full = false, suspend = false, static_only = false;
        int normal_hz = 2;
#ifdef MATERIA_PERF
        if (materia_perf_mode == MATERIA_FULL) {
            use_full = true;
            normal_hz = materia_perf_hz;
            animate = materia_perf_animation;
        } else {
            static_only = materia_perf_mode == MATERIA_STATIC;
            suspend = playing && materia_perf_mode == MATERIA_OFF;
            animate = animate && materia_perf_animation && !static_only;
            normal_hz = materia_perf_hz;
        }
        materia_perf_sample(playing, fill * TARGET_PCMBUF_CHUNK_SIZE,
                            capacity * TARGET_PCMBUF_CHUNK_SIZE);
#endif
        if (elapsed > HZ / 4)
            elapsed = HZ / 4;
        yp3_app_tick_animation(&app, elapsed * 1000 / HZ, animate && !suspend);
        if (use_full) {
            if ((app.dirty || input_changed) && TIME_AFTER(now, next_frame - 1)) {
                present((Yp3Rect){0}, true);
                next_frame = current_tick + (HZ + normal_hz - 1) / normal_hz;
            }
        } else if (!suspend) {
            bool changed_track = displayed.track != app.player.current ||
                                 displayed.playing != app.player.playing;
            bool changed_screen = !displayed.valid || displayed.screen != app.screen;
            int hz = low && normal_hz > 1 ? 1 : normal_hz;
            if (!pcm_critical && (input_changed || changed_screen || changed_track ||
                (!static_only && TIME_AFTER(now, next_frame - 1)))) {
                bool advance = input_changed || changed_track || changed_screen ||
                    (!static_only && TIME_AFTER(now, next_progress - 1));
                if (advance) {
                    visual_position = app.player.position_ms;
                    next_progress = now + HZ;
                }
                int position = app.player.position_ms;
                app.player.position_ms = visual_position;
                yp3_app_damage(&app, &displayed, &damage, input_changed,
                               !static_only, advance);
                app.player.position_ms = position;
                next_frame = now + (HZ + hz - 1) / hz;
            }
            if (!pcm_critical) {
                render_pending(playing, low);
            }
#ifdef MATERIA_PERF
            else {
                materia_perf_deferred();
            }
#endif
        }
        if (!playing && settings_pending && !keys &&
            TIME_AFTER(now, last_input_tick + 2 * HZ))
            save_settings();
    }
}
