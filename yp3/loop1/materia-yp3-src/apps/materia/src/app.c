#include "../include/yp3_damage.h"

#ifdef MATERIA_DEVICE
#include "../device/file_compat.h"
#else
#include <stdio.h>
#endif
#include <stdlib.h>
#include <string.h>

#define COL_WHITE yp3_rgb565(240, 240, 244)
#define COL_MUTED yp3_rgb565(168, 170, 188)
#define COL_YELLOW yp3_rgb565(240, 228, 66)
#define COL_CYAN yp3_rgb565(56, 200, 232)
#define COL_GRAY yp3_rgb565(152, 154, 168)
#define COL_DARK yp3_rgb565(0, 8, 56)
#define COL_GREEN yp3_rgb565(92, 228, 108)
#define COL_PINK yp3_rgb565(248, 112, 208)
#define COL_RED yp3_rgb565(232, 56, 56)
#define COL_SELECT yp3_rgb565(24, 24, 104)

static const char *menu_items[] = {
    "NOW PLAYING", "MUSIC", "PLAYLIST", "FAVORITES", "EQUALIZER",
    "BLUETOOTH", "EXTRAS", "CONFIG"
};
#define MENU_COUNT 8

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static uint32_t rng_next(uint32_t *state)
{
    uint32_t x = *state ? *state : 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void set_status(Yp3App *app, const char *text)
{
    snprintf(app->status, sizeof(app->status), "%s", text);
    app->status_until_ms = (int)app->time_ms + 1800;
    app->dirty = true;
}

static void format_time(char *dst, size_t size, int ms)
{
    if (ms < 0) {
        snprintf(dst, size, "--:--");
        return;
    }
    snprintf(dst, size, "%02d:%02d", ms / 60000, (ms / 1000) % 60);
}

static int filtered_count(const Yp3App *app)
{
    int i, count = 0;
    if (app->screen != YP3_SCREEN_FAVORITES)
        return app->player.track_count;
    for (i = 0; i < app->player.track_count; i++)
        if (yp3_player_is_favorite(&app->player, i))
            count++;
    return count;
}

static int filtered_track_index(const Yp3App *app, int position)
{
    int i, seen = 0;
    if (app->screen != YP3_SCREEN_FAVORITES)
        return position;
    for (i = 0; i < app->player.track_count; i++) {
        if (!yp3_player_is_favorite(&app->player, i))
            continue;
        if (seen == position)
            return i;
        seen++;
    }
    return -1;
}

static void ensure_list_visible(Yp3App *app)
{
    int count = filtered_count(app);
    if (count <= 0) {
        app->list_index = 0;
        app->list_scroll = 0;
        return;
    }
    app->list_index = clampi(app->list_index, 0, count - 1);
    if (app->list_index < app->list_scroll)
        app->list_scroll = app->list_index;
    if (app->list_index >= app->list_scroll + 7)
        app->list_scroll = app->list_index - 6;
    if (app->list_scroll < 0)
        app->list_scroll = 0;
}

static void character_bounds(const Yp3App *app, int *min_x, int *max_x,
                             int *min_y, int *max_y, int *draw_size)
{
    switch (app->screen) {
    case YP3_SCREEN_IDLE:
        *min_x = 8; *max_x = 85; *min_y = 42; *max_y = 79; *draw_size = 35;
        break;
    case YP3_SCREEN_NOW_PLAYING:
        *min_x = 84; *max_x = 89; *min_y = 121; *max_y = 121; *draw_size = 35;
        break;
    case YP3_SCREEN_MENU:
    default:
        *min_x = 72; *max_x = 89; *min_y = 122; *max_y = 122; *draw_size = 35;
        break;
    }
}

static void character_pick_target(Yp3App *app)
{
    int min_x, max_x, min_y, max_y, size;
    character_bounds(app, &min_x, &max_x, &min_y, &max_y, &size);
    app->char_target_x = min_x;
    app->char_target_y = min_y;
    if (max_x > min_x)
        app->char_target_x += (int)(rng_next(&app->char_rng) % (uint32_t)(max_x - min_x + 1));
    if (max_y > min_y)
        app->char_target_y += (int)(rng_next(&app->char_rng) % (uint32_t)(max_y - min_y + 1));
}

static void character_reset_for_screen(Yp3App *app)
{
    int min_x, max_x, min_y, max_y, size;
    character_bounds(app, &min_x, &max_x, &min_y, &max_y, &size);
    app->char_x = clampi(app->char_x, min_x, max_x);
    app->char_y = clampi(app->char_y, min_y, max_y);
    if (app->screen == YP3_SCREEN_MENU && app->char_x < min_x)
        app->char_x = min_x;
    character_pick_target(app);
    app->char_pause_ms = 300;
}

void yp3_app_set_screen(Yp3App *app, Yp3Screen screen)
{
    app->screen = screen;
    app->dirty = true;
    if (screen == YP3_SCREEN_MUSIC || screen == YP3_SCREEN_PLAYLIST) {
        if (app->player.current >= 0)
            app->list_index = app->player.current;
        ensure_list_visible(app);
    } else if (screen == YP3_SCREEN_FAVORITES) {
        app->list_index = 0;
        app->list_scroll = 0;
        ensure_list_visible(app);
    }
    if (screen == YP3_SCREEN_MENU || screen == YP3_SCREEN_NOW_PLAYING ||
        screen == YP3_SCREEN_IDLE)
        character_reset_for_screen(app);
}


/* Smartphone-style Bluetooth device list.  On device this table is
 * filled from the Rockbox Bluetooth stack (paired + inquiry results);
 * in the simulator it is sample data so the flow can be checked. */
static const char *bluetooth_device_names[] = {
    "HEADSET", "EARBUDS", "SPEAKER", "GAMEPAD"
};
#define BLUETOOTH_DEVICE_COUNT 4

static bool bluetooth_device_visible(const Yp3App *app, int device)
{
    return (app->bluetooth_paired_mask & (1u << device)) != 0 ||
           app->bluetooth_discovered;
}

static int bluetooth_row_count(const Yp3App *app)
{
    int rows = 2; /* POWER, SCAN */
    if (app->bluetooth_real)
        return rows + app->bluetooth_device_count;
    int i;
    for (i = 0; i < BLUETOOTH_DEVICE_COUNT; i++)
        if (bluetooth_device_visible(app, i))
            rows++;
    return rows;
}

static int bluetooth_row_device(const Yp3App *app, int row)
{
    int i;
    if (row < 2)
        return -1;
    row -= 2;
    if (app->bluetooth_real)
        return row < app->bluetooth_device_count ? row : -1;
    for (i = 0; i < BLUETOOTH_DEVICE_COUNT; i++) {
        if (!bluetooth_device_visible(app, i))
            continue;
        if (row == 0)
            return i;
        row--;
    }
    return -1;
}

void yp3_app_init(Yp3App *app)
{
    memset(app, 0, sizeof(*app));
    yp3_fb_init(&app->fb);
    yp3_player_init(&app->player);
    app->screen = YP3_SCREEN_MENU;
    app->screen_before_idle = YP3_SCREEN_MENU;
    app->character_enabled = true;
    app->character_front_only = true;
    app->sfx_enabled = true;
    app->animation_level = 1;
    app->idle_timeout_ms = 30000;
    app->album_art_size = YP3_ALBUM_ART_MAX_SIZE;
    app->bluetooth_enabled = true;
    app->bluetooth_connected_device = -1;
    app->bluetooth_paired_mask = 1u; /* HEADSET already paired */
    app->bluetooth_battery = -1;
    yp3_dsp_init(&app->dsp);
    app->fm_frequency_x10 = 802;
    app->backlight_level = 7;
    app->charge_limit = 80;
    app->alarm_hour = 7;
    app->char_x = 82;
    app->char_y = 124;
    app->char_direction = 0;
    app->char_rng = 0x6801cafeu;
    app->dirty = true;
    character_pick_target(app);
}

void yp3_app_free(Yp3App *app)
{
    yp3_sprite_free(&app->sprite);
    app->sprite_loaded = false;
}

size_t yp3_app_core_state_bytes(void)
{
    /* Host struct size minus the framebuffer and the simulator's
     * whole-library metadata array.  On device, Rockbox owns the
     * framebuffer and streams playlist/database metadata from SD. */
    size_t state = sizeof(Yp3App) - sizeof(Yp3Framebuffer) - sizeof(Yp3AlbumArt);
#ifndef MATERIA_DEVICE
    state -= sizeof(((Yp3Player *)0)->tracks);
#endif
    return state;
}

static void open_menu_item(Yp3App *app)
{
    switch (app->menu_index) {
    case 0: yp3_app_set_screen(app, YP3_SCREEN_NOW_PLAYING); break;
    case 1: yp3_app_set_screen(app, YP3_SCREEN_MUSIC); break;
    case 2: yp3_app_set_screen(app, YP3_SCREEN_PLAYLIST); break;
    case 3: yp3_app_set_screen(app, YP3_SCREEN_FAVORITES); break;
    case 4: yp3_app_set_screen(app, YP3_SCREEN_EQUALIZER); break;
    case 5: yp3_app_set_screen(app, YP3_SCREEN_BLUETOOTH); break;
    case 6: yp3_app_set_screen(app, YP3_SCREEN_EXTRAS); break;
    default: yp3_app_set_screen(app, YP3_SCREEN_CONFIG); break;
    }
    if (app->sfx_enabled)
        app->pending_sfx = 2;
}

static const char *repeat_name(Yp3RepeatMode mode)
{
    switch (mode) {
    case YP3_REPEAT_ALL: return "ALL";
    case YP3_REPEAT_ONE: return "ONE";
    case YP3_REPEAT_BGMORE: return "BGMORE";
    default: return "OFF";
    }
}

static void config_adjust(Yp3App *app, int delta)
{
    char buf[64];
    switch (app->config_index) {
    case 0:
        app->character_enabled = !app->character_enabled;
        snprintf(buf, sizeof(buf), "CHARACTER %s", app->character_enabled ? "ON" : "OFF");
        break;
    case 1:
        app->character_front_only = !app->character_front_only;
        snprintf(buf, sizeof(buf), "FACE %s", app->character_front_only ? "FRONT" : "ALL");
        break;
    case 2:
        app->sfx_enabled = !app->sfx_enabled;
        app->pending_sfx = app->sfx_enabled ? 8 : 9;
        snprintf(buf, sizeof(buf), "SFX %s", app->sfx_enabled ? "ON" : "OFF");
        break;
    case 3:
        app->animation_level = app->animation_level ? 0 : 1;
        snprintf(buf, sizeof(buf), "ANIMATION %s", app->animation_level ? "NORMAL" : "LOW");
        break;
    case 4: {
        static const int choices[] = {0, 10000, 30000, 60000};
        int i, index = 2;
        for (i = 0; i < 4; i++)
            if (choices[i] == app->idle_timeout_ms)
                index = i;
        index = clampi(index + delta, 0, 3);
        app->idle_timeout_ms = choices[index];
        if (app->idle_timeout_ms == 0)
            snprintf(buf, sizeof(buf), "IDLE OFF");
        else
            snprintf(buf, sizeof(buf), "IDLE %d SEC", app->idle_timeout_ms / 1000);
        break;
    }
    case 5:
        app->player.shuffle = !app->player.shuffle;
        snprintf(buf, sizeof(buf), "SHUFFLE %s", app->player.shuffle ? "ON" : "OFF");
        break;
    case 6: {
        int mode = (int)app->player.repeat + delta;
        if (mode < 0) mode = 3;
        if (mode > 3) mode = 0;
        app->player.repeat = (Yp3RepeatMode)mode;
        snprintf(buf, sizeof(buf), "REPEAT %s", repeat_name(app->player.repeat));
        break;
    }
    case 7: {
        static const int choices[] = {32, 40, 48};
        int i, index = 2;
        for (i = 0; i < 3; i++)
            if (choices[i] == app->album_art_size)
                index = i;
        index = clampi(index + delta, 0, 2);
        app->album_art_size = choices[index];
        snprintf(buf, sizeof(buf), "ART SIZE %d", app->album_art_size);
        break;
    }
    case 8: {
        static const char *names[] = {"CRISP", "SOFT", "THIN"};
        app->font_style = (app->font_style + delta + 3) % 3;
        yp3_font_set_style(app->font_style);
        snprintf(buf, sizeof(buf), "FONT %s", names[app->font_style]);
        break;
    }
    default:
        app->icons_mono = !app->icons_mono;
        snprintf(buf, sizeof(buf), "ICONS %s",
                 app->icons_mono ? "WHITE" : "COLOR");
        break;
    }
    set_status(app, buf);
}

void yp3_app_button(Yp3App *app, Yp3Button button, bool long_press)
{
    app->idle_ms = 0;
    app->last_input_ms = app->time_ms;
    app->dirty = true;
    if (app->screen == YP3_SCREEN_IDLE && button != YP3_BUTTON_HOME &&
        button != YP3_BUTTON_REPEAT) {
        yp3_app_set_screen(app, app->screen_before_idle);
        return;
    }
    if (app->screen == YP3_SCREEN_IDLE && button == YP3_BUTTON_REPEAT)
        yp3_app_set_screen(app, app->screen_before_idle);
    if (button == YP3_BUTTON_HOME) {
        yp3_app_set_screen(app, YP3_SCREEN_MENU);
        if (app->sfx_enabled)
            app->pending_sfx = 3;
        return;
    }
    if (button == YP3_BUTTON_REPEAT) {
        /* Up+Right chord: OFF -> ONE -> ALL -> BGMORE -> OFF.
         * Enum order is OFF/ALL/ONE/BGMORE, so map explicitly. */
        char buf[64];
        switch (app->player.repeat) {
        case YP3_REPEAT_OFF: app->player.repeat = YP3_REPEAT_ONE; break;
        case YP3_REPEAT_ONE: app->player.repeat = YP3_REPEAT_ALL; break;
        case YP3_REPEAT_ALL: app->player.repeat = YP3_REPEAT_BGMORE; break;
        default: app->player.repeat = YP3_REPEAT_OFF; break;
        }
        snprintf(buf, sizeof(buf), "REPEAT %s",
                 repeat_name(app->player.repeat));
        set_status(app, buf);
        if (app->sfx_enabled)
            app->pending_sfx = 2;
        return;
    }

    switch (app->screen) {
    case YP3_SCREEN_MENU:
        if (button == YP3_BUTTON_UP) {
            app->menu_index = (app->menu_index + MENU_COUNT - 1) % MENU_COUNT;
            if (app->sfx_enabled) app->pending_sfx = 1;
        } else if (button == YP3_BUTTON_DOWN) {
            app->menu_index = (app->menu_index + 1) % MENU_COUNT;
            if (app->sfx_enabled) app->pending_sfx = 1;
        } else if (button == YP3_BUTTON_CENTER || button == YP3_BUTTON_RIGHT) {
            open_menu_item(app);
        } else if (button == YP3_BUTTON_LEFT) {
            yp3_app_set_screen(app, YP3_SCREEN_NOW_PLAYING);
        }
        break;

    case YP3_SCREEN_NOW_PLAYING:
        if (button == YP3_BUTTON_CENTER && long_press) {
            if (app->player.current >= 0) {
                int index = app->player.current;
                bool favorite = !yp3_player_is_favorite(&app->player, index);
                yp3_player_set_favorite(&app->player, index, favorite);
                set_status(app, favorite ? "FAVORITE +" : "FAVORITE -");
            }
        } else if (button == YP3_BUTTON_CENTER) {
            yp3_player_toggle(&app->player);
            set_status(app, app->player.playing ? "PLAY" : "PAUSE");
            if (app->sfx_enabled) app->pending_sfx = 2;
        } else if (button == YP3_BUTTON_LEFT && long_press) {
            yp3_player_seek(&app->player, -15000);
            set_status(app, "SEEK -15");
        } else if (button == YP3_BUTTON_RIGHT && long_press) {
            yp3_player_seek(&app->player, 15000);
            set_status(app, "SEEK +15");
        } else if (button == YP3_BUTTON_LEFT) {
            yp3_player_previous(&app->player);
            set_status(app, "PREV TRACK");
        } else if (button == YP3_BUTTON_RIGHT) {
            yp3_player_next(&app->player, false);
            set_status(app, "NEXT TRACK");
        } else if (button == YP3_BUTTON_UP && long_press) {
            app->player.playing = false;
            app->player.position_ms = 0;
            set_status(app, "STOP");
        } else if (button == YP3_BUTTON_UP) {
            yp3_player_set_volume(&app->player, app->player.volume + 5);
        } else if (button == YP3_BUTTON_DOWN && long_press) {
            app->sound_index = (int)app->dsp.mode;
            yp3_app_set_screen(app, YP3_SCREEN_SOUND_MODE);
            if (app->sfx_enabled) app->pending_sfx = 5;
        } else if (button == YP3_BUTTON_DOWN) {
            yp3_player_set_volume(&app->player, app->player.volume - 5);
        }
        break;

    case YP3_SCREEN_MUSIC:
    case YP3_SCREEN_PLAYLIST:
    case YP3_SCREEN_FAVORITES: {
        int count = filtered_count(app);
        if (button == YP3_BUTTON_UP) {
            if (count > 0) app->list_index = (app->list_index + count - 1) % count;
            if (app->sfx_enabled) app->pending_sfx = 1;
        } else if (button == YP3_BUTTON_DOWN) {
            if (count > 0) app->list_index = (app->list_index + 1) % count;
            if (app->sfx_enabled) app->pending_sfx = 1;
        } else if (button == YP3_BUTTON_LEFT && long_press) {
            app->list_index -= 7;
        } else if (button == YP3_BUTTON_RIGHT && long_press) {
            app->list_index += 7;
        } else if (button == YP3_BUTTON_LEFT) {
            yp3_app_set_screen(app, YP3_SCREEN_MENU);
            if (app->sfx_enabled) app->pending_sfx = 3;
            return;
        } else if (button == YP3_BUTTON_CENTER && long_press) {
            int index = filtered_track_index(app, app->list_index);
            if (index >= 0) {
                bool favorite = !yp3_player_is_favorite(&app->player, index);
                yp3_player_set_favorite(&app->player, index, favorite);
                set_status(app, favorite
                                    ? "FAVORITE +" : "FAVORITE -");
                if (app->screen == YP3_SCREEN_FAVORITES)
                    ensure_list_visible(app);
            }
        } else if (button == YP3_BUTTON_CENTER || button == YP3_BUTTON_RIGHT) {
            int index = filtered_track_index(app, app->list_index);
            if (index >= 0) {
                yp3_player_play_index(&app->player, index);
                yp3_app_set_screen(app, YP3_SCREEN_NOW_PLAYING);
                if (app->sfx_enabled) app->pending_sfx = 2;
                return;
            }
        }
        ensure_list_visible(app);
        break;
    }

    case YP3_SCREEN_EQUALIZER:
        if (button == YP3_BUTTON_LEFT)
            app->eq_index = (app->eq_index + YP3_EQ_BANDS - 1) % YP3_EQ_BANDS;
        else if (button == YP3_BUTTON_RIGHT)
            app->eq_index = (app->eq_index + 1) % YP3_EQ_BANDS;
        else if (button == YP3_BUTTON_UP)
            app->player.eq[app->eq_index] =
                clampi(app->player.eq[app->eq_index] + 1, -12, 12);
        else if (button == YP3_BUTTON_DOWN)
            app->player.eq[app->eq_index] =
                clampi(app->player.eq[app->eq_index] - 1, -12, 12);
        else if (button == YP3_BUTTON_CENTER && long_press) {
            memset(app->player.eq, 0, sizeof(app->player.eq));
            set_status(app, "EQ RESET ALL");
        } else if (button == YP3_BUTTON_CENTER) {
            app->player.eq[app->eq_index] = 0;
            set_status(app, "EQ RESET");
        }
        if (app->sfx_enabled) app->pending_sfx = 1;
        break;

    case YP3_SCREEN_SOUND_MODE:
        if (button == YP3_BUTTON_UP) {
            app->sound_index = (app->sound_index + 8) % 9;
            if (app->sfx_enabled) app->pending_sfx = 1;
        } else if (button == YP3_BUTTON_DOWN) {
            app->sound_index = (app->sound_index + 1) % 9;
            if (app->sfx_enabled) app->pending_sfx = 1;
        } else if (button == YP3_BUTTON_LEFT && app->sound_index < 8) {
            yp3_app_set_screen(app, YP3_SCREEN_NOW_PLAYING);
            if (app->sfx_enabled) app->pending_sfx = 3;
            return;
        } else if ((button == YP3_BUTTON_LEFT || button == YP3_BUTTON_RIGHT) &&
                   app->sound_index == 8) {
            int delta = button == YP3_BUTTON_LEFT ? -10 : 10;
            yp3_dsp_set_mode(&app->dsp, app->dsp.mode,
                             clampi(app->dsp.intensity + delta, 0, 100));
            if (app->sfx_enabled) app->pending_sfx = 1;
        } else if (button == YP3_BUTTON_CENTER || button == YP3_BUTTON_RIGHT) {
            if (app->sound_index < 8) {
                yp3_dsp_set_mode(&app->dsp, (Yp3SoundMode)app->sound_index,
                                 app->dsp.intensity);
                set_status(app, yp3_sound_mode_name(app->dsp.mode));
                if (app->sfx_enabled) app->pending_sfx = 2;
            }
        }
        break;

    case YP3_SCREEN_BLUETOOTH: {
        int rows = bluetooth_row_count(app);
        if (app->bluetooth_index >= rows)
            app->bluetooth_index = rows - 1;
        if (button == YP3_BUTTON_UP)
            app->bluetooth_index = (app->bluetooth_index + rows - 1) % rows;
        else if (button == YP3_BUTTON_DOWN)
            app->bluetooth_index = (app->bluetooth_index + 1) % rows;
        else if (button == YP3_BUTTON_LEFT) {
            yp3_app_set_screen(app, YP3_SCREEN_MENU);
            return;
        } else if (button == YP3_BUTTON_CENTER || button == YP3_BUTTON_RIGHT) {
            int device = bluetooth_row_device(app, app->bluetooth_index);
            if (app->bluetooth_real) {
                if (app->bluetooth_index == 0)
                    app->bluetooth_request = 1;
                else if (!app->bluetooth_enabled)
                    set_status(app, "BT IS OFF");
                else if (app->bluetooth_index == 1)
                    app->bluetooth_request = 2;
                else if (device >= 0 && long_press &&
                         button == YP3_BUTTON_CENTER) {
                    app->bluetooth_request = 5;
                    app->bluetooth_request_device = device;
                } else if (device >= 0) {
                    app->bluetooth_request =
                        app->bluetooth_devices[device].state == 2 ? 4 : 3;
                    app->bluetooth_request_device = device;
                }
            } else if (app->bluetooth_index == 0) {
                app->bluetooth_enabled = !app->bluetooth_enabled;
                if (!app->bluetooth_enabled) {
                    app->bluetooth_connected = false;
                    app->bluetooth_connected_device = -1;
                    app->bluetooth_scanning = false;
                }
                set_status(app, app->bluetooth_enabled ? "BT ON" : "BT OFF");
            } else if (!app->bluetooth_enabled) {
                set_status(app, "BT IS OFF");
            } else if (app->bluetooth_index == 1) {
                app->bluetooth_scanning = !app->bluetooth_scanning;
                if (app->bluetooth_scanning)
                    app->bluetooth_discovered = true;
                set_status(app, app->bluetooth_scanning ? "SCANNING" : "SCAN STOP");
            } else if (device >= 0) {
                if (app->bluetooth_connected_device == device) {
                    app->bluetooth_connected = false;
                    app->bluetooth_connected_device = -1;
                    set_status(app, "DISCONNECTED");
                } else {
                    app->bluetooth_connected = true;
                    app->bluetooth_connected_device = device;
                    app->bluetooth_paired_mask |= (1u << device);
                    app->bluetooth_scanning = false;
                    set_status(app, "CONNECTED");
                }
            }
        }
        if (app->sfx_enabled) app->pending_sfx = 1;
        break;
    }

    case YP3_SCREEN_EXTRAS:
        if (button == YP3_BUTTON_UP)
            app->extras_index = (app->extras_index + 6) % 7;
        else if (button == YP3_BUTTON_DOWN)
            app->extras_index = (app->extras_index + 1) % 7;
        else if (button == YP3_BUTTON_LEFT) {
            yp3_app_set_screen(app, YP3_SCREEN_MENU);
            return;
        } else if (button == YP3_BUTTON_CENTER || button == YP3_BUTTON_RIGHT) {
            app->feature_index = 0;
            yp3_app_set_screen(app, YP3_SCREEN_FEATURE);
            return;
        }
        if (app->sfx_enabled) app->pending_sfx = 1;
        break;

    case YP3_SCREEN_FEATURE: {
        int rows = app->extras_index == 0 || app->extras_index == 3 ||
                   app->extras_index == 5 || app->extras_index == 6 ? 4 : 3;
        if (button == YP3_BUTTON_UP)
            app->feature_index = (app->feature_index + rows - 1) % rows;
        else if (button == YP3_BUTTON_DOWN)
            app->feature_index = (app->feature_index + 1) % rows;
        else if (button == YP3_BUTTON_LEFT && app->extras_index != 0) {
            yp3_app_set_screen(app, YP3_SCREEN_EXTRAS);
            return;
        } else if (button == YP3_BUTTON_LEFT || button == YP3_BUTTON_RIGHT ||
                   button == YP3_BUTTON_CENTER) {
            int delta = button == YP3_BUTTON_LEFT ? -1 : 1;
            if (app->extras_index == 0) {
                if (app->feature_index == 0)
                    app->fm_frequency_x10 = clampi(app->fm_frequency_x10 + delta, 760, 1080);
                else if (app->feature_index == 1)
                    app->fm_preset = (app->fm_preset + delta + 10) % 10;
                else if (app->feature_index == 3) {
                    app->recording = !app->recording;
                    app->record_source = 1;
                    set_status(app, app->recording ? "FM REC" : "REC STOP");
                } else set_status(app, "RDS READY");
            } else if (app->extras_index == 1) {
                if (app->feature_index == 0) app->record_source ^= 1;
                else if (app->feature_index == 1) app->record_format ^= 1;
                else {
                    app->recording = !app->recording;
                    set_status(app, app->recording ? "RECORDING" : "REC STOP");
                }
            } else if (app->extras_index == 5) {
                if (app->feature_index == 1) app->alarm_enabled = !app->alarm_enabled;
                else if (app->feature_index == 2)
                    app->alarm_hour = (app->alarm_hour + delta + 24) % 24;
                else if (app->feature_index == 3)
                    app->alarm_minute = (app->alarm_minute + delta * 5 + 60) % 60;
                else set_status(app, "CLOCK READY");
            } else if (app->extras_index == 6) {
                if (app->feature_index == 0)
                    app->backlight_level = clampi(app->backlight_level + delta, 0, 10);
                else if (app->feature_index == 1)
                    app->charge_limit = clampi(app->charge_limit + delta * 10, 50, 100);
                else set_status(app, app->feature_index == 2 ? "USB READY" : "BATTERY OK");
            } else {
                set_status(app, "ROCKBOX OPEN");
            }
        }
        if (app->sfx_enabled) app->pending_sfx = 1;
        break;
    }

    case YP3_SCREEN_CONFIG:
        if (button == YP3_BUTTON_UP) {
            app->config_index = (app->config_index + 9) % 10;
            if (app->sfx_enabled) app->pending_sfx = 1;
        } else if (button == YP3_BUTTON_DOWN) {
            app->config_index = (app->config_index + 1) % 10;
            if (app->sfx_enabled) app->pending_sfx = 1;
        } else if (button == YP3_BUTTON_LEFT) {
            config_adjust(app, -1);
        } else if (button == YP3_BUTTON_RIGHT || button == YP3_BUTTON_CENTER) {
            config_adjust(app, 1);
        }
        break;

    case YP3_SCREEN_IDLE:
        break;
    }
}


static int character_frame_count(const Yp3App *app)
{
    /* Animation length follows the sheet: a simple 2-frame sheet
     * (70x35, or 70x140 for four directions) alternates two frames,
     * the usual 4-frame sheet cycles four. */
    if (app->sprite_loaded && app->sprite.frames_x >= 1)
        return app->sprite.frames_x;
    return 4;
}

static void character_tick(Yp3App *app, int elapsed_ms)
{
    int dx, dy, step;
    if (!app->character_enabled)
        return;
    if (app->screen != YP3_SCREEN_MENU &&
        app->screen != YP3_SCREEN_NOW_PLAYING &&
        app->screen != YP3_SCREEN_IDLE)
        return;
    if (app->player.playing) {
        /* Constant-speed ping-pong while playing: fixed 1px per step
         * interval, remainder carried over so tick granularity does
         * not change the speed, and no random targets or pauses. */
        int min_x, max_x, min_y, max_y, size;
        /* The native panel and audio share a narrow CPU budget. One pixel
           per second keeps every animation frame without busy redraws. */
        int interval = app->animation_level ? 1000 : 1500;
        app->char_pause_ms = 0;
        character_bounds(app, &min_x, &max_x, &min_y, &max_y, &size);
        app->char_y = min_y;
        app->char_target_y = min_y;
        if (app->char_target_x != min_x && app->char_target_x != max_x)
            app->char_target_x = app->char_x <= (min_x + max_x) / 2 ?
                max_x : min_x;
        app->char_step_ms += elapsed_ms;
        while (app->char_step_ms >= interval) {
            app->char_step_ms -= interval;
            if (max_x > min_x) {
                if (app->char_x < app->char_target_x)
                    app->char_x++;
                else if (app->char_x > app->char_target_x)
                    app->char_x--;
                app->char_direction =
                    app->char_target_x >= app->char_x ? 2 : 1;
                if (app->char_x == app->char_target_x)
                    app->char_target_x =
                        app->char_target_x == max_x ? min_x : max_x;
            }
            app->char_frame = (app->char_frame + 1) % character_frame_count(app);
            app->dirty = true;
        }
        return;
    }
    if (app->char_pause_ms > 0) {
        app->char_pause_ms -= elapsed_ms;
        app->char_frame = 0;
        return;
    }
    dx = app->char_target_x - app->char_x;
    dy = app->char_target_y - app->char_y;
    if (dx == 0 && dy == 0) {
        if (app->player.playing) {
            int min_x, max_x, min_y, max_y, size;
            character_bounds(app, &min_x, &max_x, &min_y, &max_y, &size);
            app->char_target_x = app->char_x <= (min_x + max_x) / 2 ? max_x : min_x;
            app->char_target_y = app->char_y <= (min_y + max_y) / 2 ? max_y : min_y;
            dx = app->char_target_x - app->char_x;
            dy = app->char_target_y - app->char_y;
            if (dx == 0 && dy == 0) {
                app->char_step_ms += elapsed_ms;
                if (app->char_step_ms >= (app->animation_level ? 1000 : 1500)) {
                    app->char_step_ms = 0;
                    app->char_frame = (app->char_frame + 1) % character_frame_count(app);
                    app->dirty = true;
                }
                return;
            }
        } else {
            app->char_pause_ms = 700 + (int)(rng_next(&app->char_rng) % 1800);
            app->char_frame = 0;
            character_pick_target(app);
            return;
        }
    }
    app->char_step_ms += elapsed_ms;
    step = app->animation_level ? 1 : 0;
    if (app->char_step_ms < (app->animation_level ? 1000 : 1500))
        return;
    app->char_step_ms = 0;
    if (abs(dx) >= abs(dy) && dx != 0) {
        app->char_direction = dx < 0 ? 1 : 2;
        app->char_x += dx < 0 ? -1 : 1;
    } else if (dy != 0) {
        app->char_direction = dy < 0 ? 3 : 0;
        app->char_y += dy < 0 ? -1 : 1;
    }
    (void)step;
    app->char_frame = (app->char_frame + 1) % character_frame_count(app);
    app->dirty = true;
}

void yp3_app_tick_animation(Yp3App *app, int elapsed_ms, bool animate)
{
    if (elapsed_ms <= 0)
        return;
    if (elapsed_ms > 250)
        elapsed_ms = 250;
    app->time_ms += (uint32_t)elapsed_ms;
    yp3_player_tick(&app->player, elapsed_ms);
    if (app->player.playing)
        app->dirty = true;
    if (animate)
        character_tick(app, elapsed_ms);
    if (app->screen != YP3_SCREEN_IDLE && app->idle_timeout_ms > 0) {
        app->idle_ms += elapsed_ms;
        if (app->idle_ms >= app->idle_timeout_ms) {
            app->screen_before_idle = app->screen;
            yp3_app_set_screen(app, YP3_SCREEN_IDLE);
        }
    }
    /* Cursor bob and title marquee need occasional redraws even when
     * playback is paused. */
    if ((app->time_ms / 180) != ((app->time_ms - (uint32_t)elapsed_ms) / 180))
        app->dirty = true;
}

void yp3_app_tick(Yp3App *app, int elapsed_ms)
{
    yp3_app_tick_animation(app, elapsed_ms, true);
}

static void draw_cursor(Yp3Framebuffer *fb, int x, int y)
{
    yp3_draw_materia_cursor(fb, x, y - 1);
}

static void draw_progress_bar(Yp3Framebuffer *fb, int x, int y, int w,
                              int permille)
{
    /* Boxed ATB track: gray cylindrical track, pale top/left border,
     * darker right/bottom border, green cylindrical fill.  At 100%
     * the fill switches to the reference's pale-yellow full state. */
    int fill;
    bool full;
    permille = clampi(permille, 0, 1000);
    full = permille >= 1000;
    yp3_fb_rect(fb, x, y, w, 7, yp3_rgb565(49, 47, 58));
    yp3_fb_hline(fb, x + 1, y + 1, w - 2, yp3_rgb565(82, 78, 86));
    yp3_fb_hline(fb, x + 1, y + 2, w - 2, yp3_rgb565(103, 99, 99));
    yp3_fb_hline(fb, x + 1, y + 5, w - 2, yp3_rgb565(25, 25, 35));
    yp3_fb_frame(fb, x, y, w, 7,
                 yp3_rgb565(228, 230, 242),
                 yp3_rgb565(158, 159, 174),
                 yp3_rgb565(12, 12, 24));
    fill = (w - 4) * permille / 1000;
    if (fill > 0) {
        yp3_fb_hline(fb, x + 2, y + 2, fill,
                     full ? yp3_rgb565(255, 255, 212)
                          : yp3_rgb565(200, 252, 224));
        yp3_fb_hline(fb, x + 2, y + 3, fill,
                     full ? yp3_rgb565(236, 226, 156)
                          : yp3_rgb565(136, 224, 176));
        yp3_fb_hline(fb, x + 2, y + 4, fill,
                     full ? yp3_rgb565(130, 122, 62)
                          : yp3_rgb565(60, 124, 88));
    }
}

static int marquee_offset(uint32_t time_ms, int width, int w)
{
    if (width <= w - 1)
        return 0;
    int phase = (int)((time_ms / 110) % (uint32_t)(width + 28));
    return phase < 12 ? 0 : phase - 12;
}

static void draw_marquee(Yp3App *app, int x, int y, int w,
                         const char *text, uint16_t color)
{
    /* Reserve one pixel for the text shadow so glyphs never touch the
     * window frame.  Long text pauses at the start, scrolls one pixel
     * at a time, then repeats after a fixed gap. */
    int width = yp3_text_width(text);
    int clip_w = w > 1 ? w - 1 : w;
    if (width <= clip_w) {
        yp3_draw_text_shadow(&app->fb, x, y, text, color, x, clip_w);
    } else {
        int gap = 16;
        int cycle = width + gap;
        int offset = marquee_offset(app->time_ms, width, w);
        yp3_draw_text_shadow(&app->fb, x - offset, y, text, color,
                             x, clip_w);
        yp3_draw_text_shadow(&app->fb, x - offset + cycle, y, text,
                             color, x, clip_w);
    }
}

static void draw_character(Yp3App *app)
{
    int min_x, max_x, min_y, max_y, size;
    int frame_x;
    if (!app->character_enabled)
        return;
    character_bounds(app, &min_x, &max_x, &min_y, &max_y, &size);
    if (!yp3_fb_intersects(&app->fb, app->char_x, app->char_y, size, size))
        return;
    frame_x = app->char_frame;
    if (app->sprite_loaded) {
        yp3_sprite_draw(&app->fb, &app->sprite, frame_x,
                        app->character_front_only ? 0 : app->char_direction,
                        app->char_x, app->char_y, size, size);
    } else {
        /* Fallback placeholder if the SD sprite is missing: a tiny
         * spiky-haired traveller drawn from rectangles. */
        int x = app->char_x + size / 4;
        int y = app->char_y;
        int s = size / 16;
        if (s < 1) s = 1;
        yp3_fb_rect(&app->fb, x, y, 8 * s, 3 * s, COL_YELLOW);
        yp3_fb_rect(&app->fb, x + s, y + 3 * s, 6 * s, 4 * s,
                    yp3_rgb565(248, 200, 160));
        yp3_fb_rect(&app->fb, x, y + 7 * s, 8 * s, 6 * s,
                    yp3_rgb565(40, 48, 72));
        yp3_fb_rect(&app->fb, x + s, y + 13 * s, 2 * s, 3 * s, COL_DARK);
        yp3_fb_rect(&app->fb, x + 5 * s, y + 13 * s, 2 * s, 3 * s, COL_DARK);
    }
}

static void draw_header(Yp3App *app, const char *title, const char *right)
{
    yp3_fb_window(&app->fb, 2, 2, 124, 20);
    yp3_draw_text_shadow(&app->fb, 8, 8, title, COL_WHITE, 8, 78);
    if (right && right[0]) {
        int w = yp3_text_width(right);
        yp3_draw_text_shadow(&app->fb, 120 - w, 8, right, COL_MUTED, 82, 40);
    }
}


/* Tiny 8x9 menu icons, one per item.  At 128px wide these read as
 * simple silhouettes next to the label. */
static const char *menu_icons[MENU_COUNT][9] = {
    { /* NOW PLAYING: play triangle */
        "##......", "###.....", "####....", "#####...",
        "######..", "#####...", "####....", "###.....", "##......"
    },
    { /* MUSIC: note */
        "...#####", "...#...#", "...#....", "...#....",
        "...#....", ".###....", "#####...", "#####...", ".###...."
    },
    { /* PLAYLIST: list */
        "##.#####", "##......", "##.#####", "........",
        "##.#####", "##......", "##.#####", "........", "##.#####"
    },
    { /* FAVORITES: heart */
        ".##..##.", "########", "########", "########",
        ".######.", "..####..", "...##...", "...##...", "........"
    },
    { /* EQUALIZER: sliders */
        ".#..#..#", ".#..#..#", "###.#..#", ".#..#..#",
        ".#.###.#", ".#..#..#", ".#..#.##", ".#..#..#", ".#..#..#"
    },
    { /* BLUETOOTH: rune */
        "...##...", "...###..", "#..#.##.", ".###.#..",
        "..##....", ".###.#..", "#..#.##.", "...###..", "...##..."
    },
    { /* EXTRAS: grid */
        "###.###.", "###.###.", "###.###.", "........",
        "###.###.", "###.###.", "###.###.", "........", "........"
    },
    { /* CONFIG: gear */
        "...##...", "#..##..#", ".######.", "..####..",
        ".##..##.", "..####..", ".######.", "#..##..#", "...##..."
    }
};

static void draw_menu_icon(Yp3App *app, int item, int x, int y, bool selected)
{
    const uint16_t colors[MENU_COUNT] = {
        COL_CYAN, COL_WHITE, COL_MUTED, COL_PINK,
        COL_GREEN, COL_CYAN, COL_YELLOW, COL_GRAY
    };
    int row, col;
    for (row = 0; row < 9; row++)
        for (col = 0; col < 8; col++)
            if (menu_icons[item][row][col] == '#')
                yp3_fb_pixel(&app->fb, x + col, y + row,
                             app->icons_mono ?
                                 (selected ? COL_CYAN : COL_WHITE) :
                                 (selected ? COL_WHITE : colors[item]));
}

static YP3_HOT void render_menu(Yp3App *app)
{
    int i;
    draw_header(app, "MUSIC PLAYER", app->player.playing ? "PLAY" : "READY");
    yp3_fb_window(&app->fb, 2, 24, 124, 96);
    for (i = 0; i < MENU_COUNT; i++) {
        int y = 27 + i * 11;
        if (!yp3_fb_intersects(&app->fb, 4, y - 1, 120, 14))
            continue;
        bool selected = i == app->menu_index;
        if (selected)
            yp3_fb_rect(&app->fb, 5, y - 1, 118, 12, COL_SELECT);
        if (selected)
            draw_cursor(&app->fb, 7 + (int)((app->time_ms / 300) % 2), y);
        draw_menu_icon(app, i, 27, y, selected);
        yp3_draw_text_shadow(&app->fb, 38, y, menu_items[i],
                             selected ? COL_CYAN : COL_WHITE, 38, 66);
        if (i == 0)
            yp3_draw_text_shadow(&app->fb, 110, y,
                                 app->player.playing ? ">" : "||",
                                 COL_CYAN, 104, 18);
        else if (i == 1) {
            char count[12];
            snprintf(count, sizeof(count), "%d", app->player.track_count);
            yp3_draw_text_shadow(&app->fb, 112, y, count, COL_MUTED, 104, 18);
        }
    }
    yp3_fb_window(&app->fb, 2, 122, 124, 36);
    if (yp3_fb_intersects(&app->fb, 8, 125, 64, 15)) {
        const Yp3Track *track = yp3_player_current_track(&app->player);
        if (track)
            draw_marquee(app, 8, 127, 62, track->title, COL_WHITE);
        else
            yp3_draw_text_shadow(&app->fb, 8, 127, "NO MUSIC", COL_WHITE, 8, 62);
    }
    yp3_draw_text_shadow(&app->fb, 8, 140,
                         app->player.playing ? "PLAYING" : "READY",
                         COL_MUTED, 8, 62);
    draw_character(app);
}

static void sync_album_art(Yp3App *app)
{
    const Yp3Track *track = yp3_player_current_track(&app->player);
    const char *path = track ? track->path : "";
    if (strcmp(app->album_art.source_path, path) != 0)
        yp3_album_art_load_for_track(&app->album_art, path);
}

static YP3_HOT void render_now_playing(Yp3App *app)
{
    const Yp3Track *track = yp3_player_current_track(&app->player);
    char pos[12], dur[12], buf[48];
    int progress = 0;
    draw_header(app, "NOW PLAYING", app->player.playing ? "PLAY" : "PAUSE");
    yp3_fb_window(&app->fb, 2, 24, 124, 94);
    if (yp3_fb_intersects(&app->fb, 5, 30, 48, 48)) {
        sync_album_art(app);
        yp3_album_art_draw(&app->fb, &app->album_art, 5, 30, app->album_art_size);
    }
    if (!track) {
        yp3_draw_text_shadow(&app->fb, 55, 36, "NO TRACK", COL_WHITE, 55, 67);
        yp3_draw_text_shadow(&app->fb, 55, 50, "ADD MUSIC", COL_MUTED, 55, 67);
    } else {
        draw_marquee(app, 55, 32, 67, track->title, COL_WHITE);
        draw_marquee(app, 55, 45, 67, track->artist, COL_CYAN);
        draw_marquee(app, 55, 58, 67, track->album, COL_GRAY);
        snprintf(buf, sizeof(buf), "REP %s", repeat_name(app->player.repeat));
        yp3_draw_text_shadow(&app->fb, 55, 73, buf, COL_CYAN, 55, 67);
        snprintf(buf, sizeof(buf), "SHF %s",
                 app->player.shuffle ? "ON" : "OFF");
        yp3_draw_text_shadow(&app->fb, 55, 85, buf,
                             app->player.shuffle ? COL_CYAN : COL_MUTED,
                             55, 67);
        if (track->duration_ms > 0)
            progress = (int)((int64_t)app->player.position_ms * 1000 / track->duration_ms);
    }
    format_time(pos, sizeof(pos), app->player.position_ms);
    format_time(dur, sizeof(dur),
                track && track->duration_ms > 0 ? track->duration_ms : -1);
    yp3_draw_text_shadow(&app->fb, 7, 98, pos, COL_WHITE, 7, 32);
    draw_progress_bar(&app->fb, 39, 99, 50, progress);
    yp3_draw_text_shadow(&app->fb, 93, 98, dur, COL_WHITE, 93, 32);
    snprintf(buf, sizeof(buf), "VOL %d", app->player.volume);
    yp3_draw_text_shadow(&app->fb, 88, 106, buf, COL_MUTED, 86, 36);

    yp3_fb_window(&app->fb, 2, 120, 124, 38);
    draw_cursor(&app->fb, 7, 127);
    yp3_draw_text_shadow(&app->fb, 25, 127, "SOUND MODE", COL_WHITE, 25, 60);
    yp3_draw_text_shadow(&app->fb, 28, 140,
                         yp3_sound_mode_name(app->dsp.mode), COL_CYAN, 28, 54);
    draw_character(app);
}

static void render_track_list(Yp3App *app)
{
    const char *title = app->screen == YP3_SCREEN_MUSIC ? "MUSIC" :
                        app->screen == YP3_SCREEN_PLAYLIST ? "PLAYLIST" : "FAVORITES";
    char right[24];
    int count = filtered_count(app);
    int row;
    snprintf(right, sizeof(right), "%d", count);
    draw_header(app, title, right);
    yp3_fb_window(&app->fb, 2, 24, 124, 106);
    if (count == 0) {
        yp3_draw_text_shadow(&app->fb, 12, 58,
                             app->screen == YP3_SCREEN_FAVORITES
                                 ? "NO FAVORITES" : "NO MUSIC FILES",
                             COL_WHITE, 8, 112);
        yp3_draw_text_shadow(&app->fb, 12, 72, "CENTER LONG: FAV +",
                             COL_CYAN, 8, 112);
    }
    for (row = 0; row < 7; row++) {
        int position = app->list_scroll + row;
        int index, y;
        const Yp3Track *track;
        char dur[12];
        y = 32 + row * 14;
        if (!yp3_fb_intersects(&app->fb, 4, y - 2, 120, 16))
            continue;
        if (position >= count)
            break;
        index = filtered_track_index(app, position);
        if (index < 0)
            continue;
        track = yp3_player_track(&app->player, index);
        if (position == app->list_index)
            yp3_fb_rect(&app->fb, 5, y - 1, 118, 12, COL_SELECT);
        if (position == app->list_index)
            draw_cursor(&app->fb, 6 + (int)((app->time_ms / 240) % 2), y);
        if (index == app->player.current)
            yp3_draw_text_shadow(&app->fb, 24, y + 1, ">", COL_CYAN, 23, 8);
        draw_marquee(app, 31, y + 1, 55, track->title,
                     COL_WHITE);
        if (yp3_player_is_favorite(&app->player, index))
            yp3_draw_text_shadow(&app->fb, 88, y + 1, "*", COL_YELLOW, 86, 8);
        format_time(dur, sizeof(dur), track->duration_ms > 0 ? track->duration_ms : -1);
        yp3_draw_text_shadow(&app->fb, 94, y + 1, dur, COL_GRAY, 94, 30);
    }
    yp3_fb_window(&app->fb, 2, 132, 124, 26);
    yp3_draw_text_shadow(&app->fb, 8, 136, "CENTER PLAY", COL_MUTED, 8, 70);
    yp3_draw_text_shadow(&app->fb, 8, 146, "LONG FAVORITE", COL_GRAY, 8, 80);
}

static void render_equalizer(Yp3App *app)
{
    static const char *labels[] = {"60", "250", "1K", "4K", "12K"};
    char value[24];
    int i;
    snprintf(value, sizeof(value), "%+dDB", app->player.eq[app->eq_index]);
    draw_header(app, "EQUALIZER", value);
    yp3_fb_window(&app->fb, 2, 24, 124, 106);
    yp3_fb_hline(&app->fb, 10, 78, 108, COL_GRAY);
    for (i = 0; i < YP3_EQ_BANDS; i++) {
        int x = 16 + i * 22;
        int level = app->player.eq[i];
        int h = abs(level) * 3;
        uint16_t color = i == app->eq_index ? COL_YELLOW : COL_MUTED;
        if (level >= 0)
            yp3_fb_gradient_rect(&app->fb, x, 78 - h, 12, h, COL_GREEN, color);
        else
            yp3_fb_gradient_rect(&app->fb, x, 79, 12, h, color, COL_PINK);
        yp3_fb_frame(&app->fb, x, 40, 12, 76, COL_GRAY, COL_DARK, COL_DARK);
        yp3_fb_hline(&app->fb, x + 1, 78, 10, COL_WHITE);
        if (i == app->eq_index)
            draw_cursor(&app->fb, x - 2, 31);
        yp3_draw_text_shadow(&app->fb, x - 2, 119, labels[i],
                                 i == app->eq_index ? COL_CYAN : COL_WHITE,
                                 x - 4, 24);
    }
    yp3_fb_window(&app->fb, 2, 132, 124, 26);
    yp3_draw_text_shadow(&app->fb, 8, 136, "L/R BAND  U/D GAIN", COL_MUTED, 8, 112);
    yp3_draw_text_shadow(&app->fb, 8, 146, "HOME BACK", COL_GRAY, 8, 80);
}

static void render_sound_mode(Yp3App *app)
{
    int i;
    char buf[24];
    draw_header(app, "SOUND MODE", app->player.playing ? "PLAY" : "PAUSE");
    yp3_fb_window(&app->fb, 2, 24, 124, 106);
    for (i = 0; i < 9; i++) {
        int y = 29 + i * 11;
        const char *label = i < 8 ? yp3_sound_mode_name((Yp3SoundMode)i) : "INTENSITY";
        if (i == app->sound_index)
            yp3_fb_rect(&app->fb, 5, y - 1, 118, 11, COL_SELECT);
        if (i == app->sound_index)
            draw_cursor(&app->fb, 7 + (int)((app->time_ms / 300) % 2), y);
        yp3_draw_text_shadow(&app->fb, 28, y, label,
                             i < 8 && (int)app->dsp.mode == i ? COL_CYAN : COL_WHITE,
                             24, 66);
        if (i == 8) {
            snprintf(buf, sizeof(buf), "%d%%", app->dsp.intensity);
            yp3_draw_text_shadow(&app->fb, 94, y, buf, COL_CYAN, 92, 30);
        } else if ((int)app->dsp.mode == i) {
            yp3_draw_text_shadow(&app->fb, 112, y, "*", COL_CYAN, 110, 12);
        }
    }
    yp3_fb_window(&app->fb, 2, 132, 124, 26);
    yp3_draw_text_shadow(&app->fb, 8, 136, "CENTER APPLY", COL_MUTED, 8, 112);
    yp3_draw_text_shadow(&app->fb, 8, 146, "LEFT BACK", COL_GRAY, 8, 112);
}

static void render_bluetooth(Yp3App *app)
{
    int row;
    int rows = bluetooth_row_count(app);
    int y;
    draw_header(app, "BLUETOOTH", app->bluetooth_connected ? "LINK" : "");
    yp3_fb_window(&app->fb, 2, 24, 124, 104);
    if (app->bluetooth_index >= rows)
        app->bluetooth_index = rows - 1;
    for (row = 0; row < rows; row++) {
        const char *label;
        const char *value;
        int device = bluetooth_row_device(app, row);
        y = 31 + row * 13;
        if (row == 0) {
            label = "POWER";
            value = app->bluetooth_enabled ? "ON" : "OFF";
        } else if (row == 1) {
            label = "SCAN";
            value = app->bluetooth_scanning ? "SEARCH" : "START";
        } else if (app->bluetooth_real) {
            label = app->bluetooth_devices[device].name;
            value = app->bluetooth_devices[device].state == 2 ? "LINK" :
                    app->bluetooth_devices[device].state == 1 ? "PAIRED" :
                    "NEW";
        } else {
            label = bluetooth_device_names[device];
            value = app->bluetooth_connected_device == device ? "LINK" :
                    (app->bluetooth_paired_mask & (1u << device)) ? "PAIRED" :
                    "NEW";
        }
        if (row == app->bluetooth_index)
            yp3_fb_rect(&app->fb, 5, y - 1, 118, 12, COL_SELECT);
        if (row == app->bluetooth_index)
            draw_cursor(&app->fb, 7 + (int)((app->time_ms / 300) % 2), y);
        yp3_draw_text_shadow(&app->fb, 28, y, label,
                             app->bluetooth_enabled || row == 0 ?
                                 COL_WHITE : COL_MUTED, 24, 58);
        yp3_draw_text_shadow(&app->fb, 92, y, value,
                             device >= 0 &&
                                 (app->bluetooth_connected_device == device ||
                                  (app->bluetooth_real &&
                                   app->bluetooth_devices[device].state == 2)) ?
                                 COL_GREEN : COL_CYAN, 90, 32);
    }
    if (!app->bluetooth_real && !app->bluetooth_discovered)
        yp3_draw_text_shadow(&app->fb, 28, 31 + rows * 13, "SCAN FOR DEVICES",
                             COL_MUTED, 24, 92);
    yp3_fb_window(&app->fb, 2, 130, 124, 28);
    yp3_draw_text_shadow(&app->fb, 8, 134,
                         app->bluetooth_real && app->bluetooth_status[0] ?
                             app->bluetooth_status :
                         app->bluetooth_connected ? "A2DP CONNECTED" :
                         app->bluetooth_scanning ? "SEARCHING..." :
                         app->bluetooth_enabled ? "SELECT DEVICE" :
                         "BLUETOOTH OFF",
                         COL_WHITE, 8, 112);
    yp3_draw_text_shadow(&app->fb, 8, 145, app->bluetooth_real ? "OK LINK  LONG FORGET" : "CENTER OK  LEFT BACK",
                         COL_MUTED, 8, 112);
}

static const char *extras_items[] = {
    "FM RADIO", "RECORDER", "FILES", "VIDEO", "PLUGINS", "CLOCK", "SYSTEM"
};

static void render_extras(Yp3App *app)
{
    int i;
    draw_header(app, "EXTRAS", "");
    yp3_fb_window(&app->fb, 2, 24, 124, 106);
    for (i = 0; i < 7; i++) {
        int y = 32 + i * 14;
        if (i == app->extras_index)
            yp3_fb_rect(&app->fb, 5, y - 1, 118, 12, COL_SELECT);
        if (i == app->extras_index)
            draw_cursor(&app->fb, 7 + (int)((app->time_ms / 300) % 2), y);
        yp3_draw_text_shadow(&app->fb, 28, y, extras_items[i], COL_WHITE, 24, 90);
    }
    yp3_fb_window(&app->fb, 2, 132, 124, 26);
    yp3_draw_text_shadow(&app->fb, 8, 136, "CENTER OPEN", COL_MUTED, 8, 112);
    yp3_draw_text_shadow(&app->fb, 8, 146, "LEFT BACK", COL_GRAY, 8, 112);
}

static void render_feature(Yp3App *app)
{
    static const char *labels[7][4] = {
        {"FREQUENCY", "PRESET", "RDS", "FM RECORD"},
        {"SOURCE", "FORMAT", "RECORD", ""},
        {"FOLDERS", "DATABASE", "PLAYLISTS", ""},
        {"AVI", "MKV", "MP4", ""},
        {"GAMES", "TOOLS", "DEMOS", ""},
        {"TIME", "ALARM", "HOUR", "MINUTE"},
        {"BACKLIGHT", "CHARGE MAX", "USB STORAGE", "BATTERY"}
    };
    char values[4][24];
    int rows = app->extras_index == 0 || app->extras_index == 3 ||
               app->extras_index == 5 || app->extras_index == 6 ? 4 : 3;
    int i;
    for (i = 0; i < 4; i++) snprintf(values[i], sizeof(values[i]), "OPEN");
    if (app->extras_index == 0) {
        snprintf(values[0], sizeof(values[0]), "%d.%d", app->fm_frequency_x10 / 10,
                 app->fm_frequency_x10 % 10);
        snprintf(values[1], sizeof(values[1]), "%d", app->fm_preset + 1);
        snprintf(values[2], sizeof(values[2]), "READY");
        snprintf(values[3], sizeof(values[3]), "%s", app->recording ? "STOP" : "START");
    } else if (app->extras_index == 1) {
        snprintf(values[0], sizeof(values[0]), "%s", app->record_source ? "FM" : "MIC");
        snprintf(values[1], sizeof(values[1]), "%s", app->record_format ? "MP3" : "WAV");
        snprintf(values[2], sizeof(values[2]), "%s", app->recording ? "STOP" : "START");
    } else if (app->extras_index == 5) {
        snprintf(values[0], sizeof(values[0]), "READY");
        snprintf(values[1], sizeof(values[1]), "%s", app->alarm_enabled ? "ON" : "OFF");
        snprintf(values[2], sizeof(values[2]), "%02d", app->alarm_hour);
        snprintf(values[3], sizeof(values[3]), "%02d", app->alarm_minute);
    } else if (app->extras_index == 6) {
        snprintf(values[0], sizeof(values[0]), "%d", app->backlight_level);
        snprintf(values[1], sizeof(values[1]), "%d%%", app->charge_limit);
        snprintf(values[2], sizeof(values[2]), "READY");
        snprintf(values[3], sizeof(values[3]), "%d%%", app->player.battery);
    }
    draw_header(app, extras_items[app->extras_index],
                app->recording ? "REC" : "");
    yp3_fb_window(&app->fb, 2, 24, 124, 106);
    for (i = 0; i < rows; i++) {
        int y = 36 + i * 20;
        if (i == app->feature_index)
            yp3_fb_rect(&app->fb, 5, y - 1, 118, 14, COL_SELECT);
        if (i == app->feature_index)
            draw_cursor(&app->fb, 7 + (int)((app->time_ms / 300) % 2), y);
        yp3_draw_text_shadow(&app->fb, 28, y, labels[app->extras_index][i],
                             COL_WHITE, 24, 62);
        yp3_draw_text_shadow(&app->fb, 92, y, values[i], COL_CYAN, 90, 32);
    }
    yp3_fb_window(&app->fb, 2, 132, 124, 26);
    yp3_draw_text_shadow(&app->fb, 8, 136, "L/R CHANGE", COL_MUTED, 8, 112);
    yp3_draw_text_shadow(&app->fb, 8, 146,
                         app->extras_index == 0 ? "HOME BACK" : "LEFT BACK",
                         COL_GRAY, 8, 112);
}

static void render_config(Yp3App *app)
{
    static const char *labels[] = {
        "CHARACTER", "FACE", "SFX", "ANIMATION",
        "IDLE TIME", "SHUFFLE", "REPEAT", "ART SIZE", "FONT", "ICONS"
    };
    char values[10][24];
    int i;
    snprintf(values[0], sizeof(values[0]), "%s", app->character_enabled ? "ON" : "OFF");
    snprintf(values[1], sizeof(values[1]), "%s", app->character_front_only ? "FRONT" : "ALL");
    snprintf(values[2], sizeof(values[2]), "%s", app->sfx_enabled ? "ON" : "OFF");
    snprintf(values[3], sizeof(values[3]), "%s", app->animation_level ? "NORM" : "LOW");
    if (app->idle_timeout_ms == 0)
        snprintf(values[4], sizeof(values[4]), "OFF");
    else
        snprintf(values[4], sizeof(values[4]), "%dS", app->idle_timeout_ms / 1000);
    snprintf(values[5], sizeof(values[5]), "%s", app->player.shuffle ? "ON" : "OFF");
    snprintf(values[6], sizeof(values[6]), "%s", repeat_name(app->player.repeat));
    snprintf(values[7], sizeof(values[7]), "%d", app->album_art_size);
    snprintf(values[8], sizeof(values[8]), "%s",
             app->font_style == 1 ? "SOFT" :
             app->font_style == 2 ? "THIN" : "CRISP");
    snprintf(values[9], sizeof(values[9]), "%s",
             app->icons_mono ? "WHITE" : "COLOR");

    draw_header(app, "CONFIG", "");
    yp3_fb_window(&app->fb, 2, 24, 124, 106);
    for (i = 0; i < 10; i++) {
        int y = 27 + i * 10;
        if (i == app->config_index)
            yp3_fb_rect(&app->fb, 5, y - 1, 118, 10, COL_SELECT);
        if (i == app->config_index)
            draw_cursor(&app->fb, 7 + (int)((app->time_ms / 300) % 2), y);
        yp3_draw_text_shadow(&app->fb, 28, y, labels[i],
                             COL_WHITE,
                             24, 66);
        yp3_draw_text_shadow(&app->fb, 96, y, values[i], COL_CYAN, 94, 30);
    }
    yp3_fb_window(&app->fb, 2, 132, 124, 26);
    yp3_draw_text_shadow(&app->fb, 8, 136, "L/R CHANGE", COL_MUTED, 8, 80);
    yp3_draw_text_shadow(&app->fb, 8, 146, "HOME BACK", COL_GRAY, 8, 80);
}

static void render_idle(Yp3App *app)
{
    const Yp3Track *track = yp3_player_current_track(&app->player);
    char pos[12], dur[12], buf[48];
    int i, progress = 0;
    draw_header(app, "IDLE", app->player.playing ? "PLAY" : "PAUSE");
    yp3_fb_window(&app->fb, 2, 24, 124, 94);
    for (i = 0; i < 30; i++) {
        uint32_t hash = (uint32_t)(i + 1) * 2654435761u;
        int x = 8 + (int)((hash >> 8) % 112u);
        int y = 42 + (int)((hash >> 20) % 62u);
        yp3_fb_pixel(&app->fb, x, y, (i % 6 == 0) ? COL_WHITE : COL_MUTED);
    }
    if (track) {
        draw_marquee(app, 8, 30, 112, track->title, COL_WHITE);
        if (track->duration_ms > 0)
            progress = (int)((int64_t)app->player.position_ms * 1000 / track->duration_ms);
    }
    draw_character(app);
    yp3_fb_window(&app->fb, 2, 120, 124, 38);
    format_time(pos, sizeof(pos), app->player.position_ms);
    format_time(dur, sizeof(dur),
                track && track->duration_ms > 0 ? track->duration_ms : -1);
    yp3_draw_text_shadow(&app->fb, 7, 127, pos, COL_WHITE, 7, 32);
    draw_progress_bar(&app->fb, 39, 128, 50, progress);
    yp3_draw_text_shadow(&app->fb, 93, 127, dur, COL_WHITE, 93, 32);
    snprintf(buf, sizeof(buf), "REP %s  SHUF %s",
             repeat_name(app->player.repeat),
             app->player.shuffle ? "ON" : "OFF");
    yp3_draw_text_shadow(&app->fb, 7, 141, buf, COL_MUTED, 7, 112);
}

void yp3_app_memory_stats(const Yp3App *app, Yp3MemoryStats *stats)
{
    if (!stats)
        return;
    memset(stats, 0, sizeof(*stats));
    stats->framebuffer_bytes = YP3_FRAMEBUFFER_BYTES;
    stats->core_state_bytes = yp3_app_core_state_bytes();
    stats->track_metadata_bytes = yp3_player_catalog_bytes(&app->player);
    stats->builtin_font_bytes = yp3_font_builtin_bytes();
    stats->bdf_font_bytes = yp3_font_bdf_memory_bytes();
    stats->sprite_bytes = app->sprite.pixel_bytes +
        (size_t)app->sprite.palette_count * sizeof(uint16_t);
    stats->album_art_buffer_bytes = YP3_ALBUM_ART_BUFFER_BYTES;
    stats->album_art_encoded_bytes = app->album_art.encoded_bytes;
    stats->album_decoder_peak_bytes = app->album_art.decoder_peak_bytes;
}

static void render_debug(Yp3App *app)
{
    char buf[64];
    Yp3MemoryStats stats;
    int dirty_percent = app->fb.dirty.w * app->fb.dirty.h * 100 /
                        (YP3_LCD_WIDTH * YP3_LCD_HEIGHT);
    yp3_app_memory_stats(app, &stats);
    yp3_fb_rect(&app->fb, 2, 2, 116, 86, COL_DARK);
    yp3_fb_frame(&app->fb, 2, 2, 116, 86, COL_YELLOW, COL_GRAY, COL_DARK);
    snprintf(buf, sizeof(buf), "FPS %d DRAW %dUS", app->fps, app->render_us);
    yp3_draw_text(&app->fb, 6, 6, buf, COL_YELLOW, 4, 112);
    snprintf(buf, sizeof(buf), "DIRTY %d%% FB %uK", dirty_percent,
             (unsigned)(stats.framebuffer_bytes / 1024));
    yp3_draw_text(&app->fb, 6, 16, buf, COL_WHITE, 4, 112);
    snprintf(buf, sizeof(buf), "CORE %uB FNT %uK",
             (unsigned)stats.core_state_bytes,
             (unsigned)((stats.builtin_font_bytes + stats.bdf_font_bytes) / 1024));
    yp3_draw_text(&app->fb, 6, 26, buf, COL_WHITE, 4, 112);
    snprintf(buf, sizeof(buf), "SPR %uK ART %uK",
             (unsigned)(stats.sprite_bytes / 1024),
             (unsigned)(stats.album_art_buffer_bytes / 1024));
    yp3_draw_text(&app->fb, 6, 36, buf, COL_WHITE, 4, 112);
    snprintf(buf, sizeof(buf), "DEC PEAK %uK",
             (unsigned)(stats.album_decoder_peak_bytes / 1024));
    yp3_draw_text(&app->fb, 6, 46, buf, COL_CYAN, 4, 112);
    snprintf(buf, sizeof(buf), "TRACKS %uK",
             (unsigned)(stats.track_metadata_bytes / 1024));
    yp3_draw_text(&app->fb, 6, 56, buf, COL_MUTED, 4, 112);
    snprintf(buf, sizeof(buf), "ART %s %dx%d",
             app->album_art.loaded ? "OK" : "DEFAULT",
             app->album_art.width, app->album_art.height);
    yp3_draw_text(&app->fb, 6, 66, buf, COL_MUTED, 4, 112);
}

YP3_HOT void yp3_app_render_region(Yp3App *app, Yp3Rect region)
{
    app->fb.clip = region;
    yp3_fb_begin_frame(&app->fb);
    yp3_fb_gradient_rect(&app->fb, 0, 0, YP3_LCD_WIDTH, YP3_LCD_HEIGHT,
                         yp3_rgb565(0, 4, 40), yp3_rgb565(0, 40, 112));
    switch (app->screen) {
    case YP3_SCREEN_MENU: render_menu(app); break;
    case YP3_SCREEN_NOW_PLAYING: render_now_playing(app); break;
    case YP3_SCREEN_MUSIC:
    case YP3_SCREEN_PLAYLIST:
    case YP3_SCREEN_FAVORITES: render_track_list(app); break;
    case YP3_SCREEN_EQUALIZER: render_equalizer(app); break;
    case YP3_SCREEN_SOUND_MODE: render_sound_mode(app); break;
    case YP3_SCREEN_BLUETOOTH: render_bluetooth(app); break;
    case YP3_SCREEN_EXTRAS: render_extras(app); break;
    case YP3_SCREEN_FEATURE: render_feature(app); break;
    case YP3_SCREEN_CONFIG: render_config(app); break;
    case YP3_SCREEN_IDLE: render_idle(app); break;
    }
    if (app->status[0] && (int)app->time_ms < app->status_until_ms) {
        int w = yp3_text_width(app->status) + 12;
        int x = (YP3_LCD_WIDTH - w) / 2;
        if (w > 120) { w = 120; x = 4; }
        yp3_fb_window(&app->fb, x, 142, w, 16);
        yp3_draw_text_shadow(&app->fb, x + 6, 146, app->status,
                             COL_YELLOW, x + 4, w - 8);
    }
    if (app->debug_overlay)
        render_debug(app);
    app->fb.clip = (Yp3Rect){0};
}

void yp3_app_render(Yp3App *app)
{
    yp3_app_render_region(app, (Yp3Rect){0});
    app->dirty = false;
}

void yp3_damage_add(Yp3Damage *damage, Yp3Rect rect)
{
    int left = clampi(rect.x, 0, YP3_LCD_WIDTH);
    int right = clampi(rect.x + rect.w, 0, YP3_LCD_WIDTH);
    int top = clampi(rect.y, 0, YP3_LCD_HEIGHT);
    int bottom = clampi(rect.y + rect.h, 0, YP3_LCD_HEIGHT);
    if (left >= right)
        return;
    for (int y = top; y < bottom; ++y) {
        if (!damage->right[y] || left < damage->left[y])
            damage->left[y] = left;
        if (right > damage->right[y])
            damage->right[y] = right;
    }
}

bool yp3_damage_take(Yp3Damage *damage, Yp3Rect *rect, int max_rows)
{
    int first = 0;
    while (first < YP3_LCD_HEIGHT && !damage->right[first])
        ++first;
    if (first == YP3_LCD_HEIGHT || max_rows <= 0)
        return false;
    int left = damage->left[first], right = damage->right[first];
    int row = first;
    while (row < YP3_LCD_HEIGHT && row - first < max_rows && damage->right[row]) {
        if (damage->left[row] < left)
            left = damage->left[row];
        if (damage->right[row] > right)
            right = damage->right[row];
        damage->right[row++] = 0;
    }
    *rect = (Yp3Rect){left, first, right - left, row - first};
    return true;
}

static bool list_screen(Yp3Screen screen)
{
    return screen == YP3_SCREEN_MUSIC || screen == YP3_SCREEN_PLAYLIST ||
           screen == YP3_SCREEN_FAVORITES;
}

static int cursor_y_for_view(const Yp3App *app)
{
    switch (app->screen) {
    case YP3_SCREEN_MENU: return 27 + app->menu_index * 11;
    case YP3_SCREEN_MUSIC:
    case YP3_SCREEN_PLAYLIST:
    case YP3_SCREEN_FAVORITES:
        return 32 + (app->list_index - app->list_scroll) * 14;
    case YP3_SCREEN_SOUND_MODE: return 29 + app->sound_index * 11;
    case YP3_SCREEN_BLUETOOTH: return 31 + app->bluetooth_index * 13;
    case YP3_SCREEN_EXTRAS: return 32 + app->extras_index * 14;
    case YP3_SCREEN_FEATURE: return 36 + app->feature_index * 20;
    case YP3_SCREEN_CONFIG: return 27 + app->config_index * 10;
    default: return -32;
    }
}

static Yp3View capture_view(Yp3App *app, bool animate)
{
    const Yp3Player *player = &app->player;
    Yp3View view = {
        .valid = true, .screen = app->screen, .track = player->current,
        .count = player->track_count, .playing = player->playing,
        .menu = app->menu_index, .list_scroll = app->list_scroll,
        .list_index = app->list_index, .battery = player->battery, .volume = player->volume,
        .repeat = player->repeat, .shuffle = player->shuffle, .sound = app->dsp.mode,
        .font = app->font_style, .icons_mono = app->icons_mono, .jacket = app->album_art_size,
        .seconds = player->position_ms / 1000, .cursor_y = cursor_y_for_view(app),
        .bob = animate ? (app->time_ms / (list_screen(app->screen) ? 240 : 300)) % 2 : 0,
        .status_visible = app->status[0] && (int)app->time_ms < app->status_until_ms,
        .status_until = app->status_until_ms,
    };
    const bool character_screen = app->screen == YP3_SCREEN_MENU ||
        app->screen == YP3_SCREEN_NOW_PLAYING || app->screen == YP3_SCREEN_IDLE;
    if (character_screen) {
        int duration = player->current >= 0 && player->current < player->track_count
                     ? yp3_player_track_duration(player, player->current) : 0;
        if (duration > 0) {
            int permille = (int)((int64_t)player->position_ms * 1000 / duration);
            view.progress = clampi(permille, 0, 1000) * 46 / 1000;
        }
        if (app->character_enabled) {
            int min_x, max_x, min_y, max_y, size;
            character_bounds(app, &min_x, &max_x, &min_y, &max_y, &size);
            view.character = (Yp3Rect){app->char_x, app->char_y, size, size};
            view.char_direction = app->character_front_only ? 0 : app->char_direction;
            view.char_frame = app->char_frame;
        }
        const Yp3Track *track = yp3_player_current_track(player);
        if (track && animate) {
            int title_w = app->screen == YP3_SCREEN_MENU ? 62 :
                app->screen == YP3_SCREEN_IDLE ? 112 : 67;
            view.marquee[0] = marquee_offset(app->time_ms, yp3_text_width(track->title), title_w);
            if (app->screen == YP3_SCREEN_NOW_PLAYING) {
                view.marquee[1] = marquee_offset(app->time_ms, yp3_text_width(track->artist), 67);
                view.marquee[2] = marquee_offset(app->time_ms, yp3_text_width(track->album), 67);
            }
        }
    } else if (animate && list_screen(app->screen)) {
        int count = filtered_count(app);
        for (int row = 0; row < 7 && row + app->list_scroll < count; ++row) {
            int index = filtered_track_index(app, row + app->list_scroll);
            const Yp3Track *track = yp3_player_track(player, index);
            if (track)
                view.marquee[row] = marquee_offset(app->time_ms, yp3_text_width(track->title), 55);
        }
    }
    return view;
}

void yp3_app_damage(Yp3App *app, Yp3View *previous, Yp3Damage *damage,
                    bool input_changed, bool animate, bool update_progress)
{
    Yp3View old = *previous;
    Yp3View now = capture_view(app, animate);
    bool screen_change = !old.valid || now.screen != old.screen ||
        now.font != old.font || app->debug_overlay;
    if (screen_change) {
        yp3_damage_add(damage, (Yp3Rect){0, 0, YP3_LCD_WIDTH, YP3_LCD_HEIGHT});
        *previous = now;
        return;
    }

    if (now.status_visible != old.status_visible ||
        (now.status_visible && (input_changed || now.status_until != old.status_until)))
        yp3_damage_add(damage, (Yp3Rect){4, 142, 120, 17});
    if (now.playing != old.playing)
        yp3_damage_add(damage, (Yp3Rect){80, 5, 44, 15});
    if (memcmp(&now.character, &old.character, sizeof(now.character)) ||
        now.char_frame != old.char_frame || now.char_direction != old.char_direction) {
        yp3_damage_add(damage, old.character);
        yp3_damage_add(damage, now.character);
    }
    if (now.bob != old.bob || now.cursor_y != old.cursor_y) {
        yp3_damage_add(damage, (Yp3Rect){4, old.cursor_y - 1, 24, 13});
        yp3_damage_add(damage, (Yp3Rect){4, now.cursor_y - 1, 24, 13});
    }

    bool track_changed = now.track != old.track || now.count != old.count;
    if (now.screen == YP3_SCREEN_MENU) {
        if (now.menu != old.menu) {
            yp3_damage_add(damage, (Yp3Rect){5, 26 + old.menu * 11, 118, 13});
            yp3_damage_add(damage, (Yp3Rect){5, 26 + now.menu * 11, 118, 13});
        }
        if (now.icons_mono != old.icons_mono)
            yp3_damage_add(damage, (Yp3Rect){27, 27, 8, 86});
        if (now.playing != old.playing) {
            yp3_damage_add(damage, (Yp3Rect){103, 25, 21, 16});
            yp3_damage_add(damage, (Yp3Rect){8, 137, 62, 17});
        }
        if (now.count != old.count)
            yp3_damage_add(damage, (Yp3Rect){103, 36, 21, 16});
        if (track_changed || now.marquee[0] != old.marquee[0])
            yp3_damage_add(damage, (Yp3Rect){8, 125, 64, 16});
    } else if (now.screen == YP3_SCREEN_NOW_PLAYING || now.screen == YP3_SCREEN_IDLE) {
        bool idle = now.screen == YP3_SCREEN_IDLE;
        int time_y = idle ? 127 : 98;
        if (track_changed)
            yp3_damage_add(damage, idle ? (Yp3Rect){7, 27, 114, 16} :
                                         (Yp3Rect){5, 27, 117, 67});
        if (!idle && now.jacket != old.jacket)
            yp3_damage_add(damage, (Yp3Rect){5, 30, 48, 48});
        for (int i = 0; i < (idle ? 1 : 3); ++i)
            if (now.marquee[i] != old.marquee[i])
                yp3_damage_add(damage, idle ? (Yp3Rect){8, 28, 112, 15} :
                                             (Yp3Rect){55, 30 + 13 * i, 67, 14});
        if (now.repeat != old.repeat || now.shuffle != old.shuffle)
            yp3_damage_add(damage, idle ? (Yp3Rect){7, 139, 112, 15} :
                                         (Yp3Rect){55, 71, 67, 27});
        if (!idle && now.volume != old.volume)
            yp3_damage_add(damage, (Yp3Rect){86, 104, 36, 14});
        if (!idle && now.sound != old.sound)
            yp3_damage_add(damage, (Yp3Rect){28, 138, 54, 15});
        if (now.seconds != old.seconds || track_changed)
            yp3_damage_add(damage, (Yp3Rect){7, time_y - 2, track_changed ? 118 : 32, 14});
        if (now.progress != old.progress && (update_progress || track_changed))
            yp3_damage_add(damage, (Yp3Rect){39, time_y + 1, 50, 7});
    } else if (list_screen(now.screen)) {
        if (track_changed || input_changed || now.list_scroll != old.list_scroll) {
            yp3_damage_add(damage, (Yp3Rect){4, 6, 120, 124});
        } else {
            for (int i = 0; i < 7; ++i)
                if (now.marquee[i] != old.marquee[i])
                    yp3_damage_add(damage, (Yp3Rect){31, 31 + i * 14, 55, 15});
        }
    } else if (input_changed ||
               (now.screen == YP3_SCREEN_FEATURE && now.battery != old.battery)) {
        yp3_damage_add(damage, (Yp3Rect){4, 5, 120, 151});
    }
    if (!update_progress && !track_changed)
        now.progress = old.progress;
    *previous = now;
}

int yp3_app_save_config(const Yp3App *app, const char *path)
{
    FILE *f = fopen(path, "w");
    int i;
    if (!f)
        return -1;
    fprintf(f, "character=%d\n", app->character_enabled ? 1 : 0);
    fprintf(f, "character_front_only=%d\n", app->character_front_only ? 1 : 0);
    fprintf(f, "sfx=%d\n", app->sfx_enabled ? 1 : 0);
    fprintf(f, "bluetooth=%d\n", app->bluetooth_enabled ? 1 : 0);
    fprintf(f, "bluetooth_paired=%u\n", app->bluetooth_paired_mask);
    fprintf(f, "sound_mode=%d,%d\n", (int)app->dsp.mode, app->dsp.intensity);
    fprintf(f, "fm_frequency_x10=%d\n", app->fm_frequency_x10);
    fprintf(f, "backlight=%d\n", app->backlight_level);
    fprintf(f, "charge_limit=%d\n", app->charge_limit);
    fprintf(f, "alarm=%d,%d,%d\n", app->alarm_enabled ? 1 : 0,
            app->alarm_hour, app->alarm_minute);
    fprintf(f, "animation=%d\n", app->animation_level);
    fprintf(f, "idle_timeout_ms=%d\n", app->idle_timeout_ms);
    fprintf(f, "volume=%d\n", app->player.volume);
    fprintf(f, "battery=%d\n", app->player.battery);
    fprintf(f, "shuffle=%d\n", app->player.shuffle ? 1 : 0);
    fprintf(f, "repeat=%d\n", (int)app->player.repeat);
    fprintf(f, "album_art_size=%d\n", app->album_art_size);
    fprintf(f, "font_style=%d\n", app->font_style);
    fprintf(f, "icons_mono=%d\n", app->icons_mono ? 1 : 0);
    fprintf(f, "eq=%d,%d,%d,%d,%d\n", app->player.eq[0], app->player.eq[1],
            app->player.eq[2], app->player.eq[3], app->player.eq[4]);
    for (i = 0; i < app->player.track_count; i++)
        if (yp3_player_is_favorite(&app->player, i))
            fprintf(f, "favorite=%s\n", yp3_player_track(&app->player, i)->path);
    return fclose(f) == 0 ? 0 : -1;
}

int yp3_app_load_config(Yp3App *app, const char *path)
{
    FILE *f = fopen(path, "r");
    char line[640];
    if (!f)
        return -1;
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        char *value;
        size_t len;
        if (!eq)
            continue;
        *eq = '\0';
        value = eq + 1;
        len = strlen(value);
        while (len > 0 && (value[len - 1] == '\n' || value[len - 1] == '\r'))
            value[--len] = '\0';
        if (strcmp(line, "character") == 0)
            app->character_enabled = atoi(value) != 0;
        else if (strcmp(line, "character_front_only") == 0)
            app->character_front_only = atoi(value) != 0;
        else if (strcmp(line, "sfx") == 0)
            app->sfx_enabled = atoi(value) != 0;
        else if (strcmp(line, "bluetooth") == 0)
            app->bluetooth_enabled = atoi(value) != 0;
        else if (strcmp(line, "bluetooth_paired") == 0)
            app->bluetooth_paired_mask =
                (unsigned)atoi(value) & ((1u << BLUETOOTH_DEVICE_COUNT) - 1u);
        else if (strcmp(line, "sound_mode") == 0) {
            int mode, intensity;
            if (sscanf(value, "%d,%d", &mode, &intensity) == 2)
                yp3_dsp_set_mode(&app->dsp, (Yp3SoundMode)clampi(mode, 0, 7),
                                 intensity);
        }
        else if (strcmp(line, "fm_frequency_x10") == 0)
            app->fm_frequency_x10 = clampi(atoi(value), 760, 1080);
        else if (strcmp(line, "backlight") == 0)
            app->backlight_level = clampi(atoi(value), 0, 10);
        else if (strcmp(line, "charge_limit") == 0)
            app->charge_limit = clampi(atoi(value), 50, 100);
        else if (strcmp(line, "alarm") == 0) {
            int enabled, hour, minute;
            if (sscanf(value, "%d,%d,%d", &enabled, &hour, &minute) == 3) {
                app->alarm_enabled = enabled != 0;
                app->alarm_hour = clampi(hour, 0, 23);
                app->alarm_minute = clampi(minute, 0, 59);
            }
        }
        else if (strcmp(line, "animation") == 0)
            app->animation_level = atoi(value) ? 1 : 0;
        else if (strcmp(line, "idle_timeout_ms") == 0)
            app->idle_timeout_ms = clampi(atoi(value), 0, 300000);
        else if (strcmp(line, "volume") == 0)
            yp3_player_set_volume(&app->player, atoi(value));
        else if (strcmp(line, "battery") == 0)
            app->player.battery = clampi(atoi(value), 0, 100);
        else if (strcmp(line, "shuffle") == 0)
            app->player.shuffle = atoi(value) != 0;
        else if (strcmp(line, "repeat") == 0)
            app->player.repeat = (Yp3RepeatMode)clampi(atoi(value), 0, 3);
        else if (strcmp(line, "album_art_size") == 0) {
            int size = atoi(value);
            app->album_art_size = size == 32 || size == 40 ? size : 48;
        }
        else if (strcmp(line, "font_style") == 0) {
            app->font_style = clampi(atoi(value), 0, 2);
            yp3_font_set_style(app->font_style);
        }
        else if (strcmp(line, "icons_mono") == 0)
            app->icons_mono = atoi(value) != 0;
        else if (strcmp(line, "eq") == 0) {
            int a, b, c, d, e;
            if (sscanf(value, "%d,%d,%d,%d,%d", &a, &b, &c, &d, &e) == 5) {
                app->player.eq[0] = clampi(a, -12, 12);
                app->player.eq[1] = clampi(b, -12, 12);
                app->player.eq[2] = clampi(c, -12, 12);
                app->player.eq[3] = clampi(d, -12, 12);
                app->player.eq[4] = clampi(e, -12, 12);
            }
        } else if (strcmp(line, "favorite") == 0) {
            int i;
            for (i = 0; i < app->player.track_count; i++)
                if (strcmp(yp3_player_track(&app->player, i)->path, value) == 0)
                    yp3_player_set_favorite(&app->player, i, true);
        }
    }
    fclose(f);
    app->dirty = true;
    return 0;
}
