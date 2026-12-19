/* YP3 FFVII-style custom music player prototype.
 *
 * The portable core deliberately knows nothing about X11, Win32, SDL or
 * Rockbox.  A host simulator (or, later, a Rockbox core patch) supplies
 * buttons, time, files and audio; this code owns the 128x160 RGB565
 * framebuffer, UI state and rendering.
 *
 * Licence: GPL-2.0-or-later, matching the Rockbox integration target.
 */
#ifndef YP3FF7_H
#define YP3FF7_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Hot render/DSP code must run from SRAM on device: core code otherwise
 * executes from uncached XIP flash (see fork app.lds SRAM_FUNCTIONS). */
#if defined(MATERIA_DEVICE) && defined(__arm__)
#define YP3_HOT __attribute__((section(".icode"), noinline))
#else
#define YP3_HOT
#endif

#define YP3_LCD_WIDTH 128
#define YP3_LCD_HEIGHT 160
#define YP3_FRAMEBUFFER_BYTES (YP3_LCD_WIDTH * YP3_LCD_HEIGHT * 2)
#define YP3_MAX_TRACKS 400
#define YP3_EQ_BANDS 5
#define YP3_ALBUM_ART_MAX_SIZE 48
#define YP3_ALBUM_ART_BUFFER_BYTES \
    (YP3_ALBUM_ART_MAX_SIZE * YP3_ALBUM_ART_MAX_SIZE * 2)

typedef struct {
    int x, y, w, h;
} Yp3Rect;

typedef struct {
#ifdef MATERIA_NATIVE_LCD
    uint16_t *px;
#else
    uint16_t px[YP3_LCD_WIDTH * YP3_LCD_HEIGHT];
#endif
    Yp3Rect dirty;
    Yp3Rect clip; /* Empty width means no clip. */
    uint32_t pixels_written;
    uint32_t draw_calls;
} Yp3Framebuffer;

static inline uint16_t yp3_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xf8u) << 8) | ((g & 0xfcu) << 3) | (b >> 3));
}

static inline bool yp3_fb_intersects(const Yp3Framebuffer *fb, int x, int y, int w, int h)
{
    Yp3Rect c = fb->clip;
    return !c.w || (x < c.x + c.w && x + w > c.x &&
                    y < c.y + c.h && y + h > c.y);
}

void yp3_fb_init(Yp3Framebuffer *fb);
void yp3_fb_begin_frame(Yp3Framebuffer *fb);
void yp3_fb_pixel(Yp3Framebuffer *fb, int x, int y, uint16_t color);
uint16_t yp3_fb_get_pixel(const Yp3Framebuffer *fb, int x, int y);
void yp3_fb_rect(Yp3Framebuffer *fb, int x, int y, int w, int h, uint16_t color);
void yp3_fb_gradient_rect(Yp3Framebuffer *fb, int x, int y, int w, int h,
                          uint16_t top_left, uint16_t bottom_right);
void yp3_fb_hline(Yp3Framebuffer *fb, int x, int y, int w, uint16_t color);
void yp3_fb_vline(Yp3Framebuffer *fb, int x, int y, int h, uint16_t color);
void yp3_fb_frame(Yp3Framebuffer *fb, int x, int y, int w, int h,
                  uint16_t outer, uint16_t inner, uint16_t shadow);
void yp3_fb_window(Yp3Framebuffer *fb, int x, int y, int w, int h);
int yp3_fb_write_bmp(const Yp3Framebuffer *fb, const char *path, int scale);

/* Text: UTF-8 in, 6x8 ASCII and 8x8 Japanese bitmap glyphs out.  An
 * optional BDF font (for example Misaki) can be loaded by the simulator
 * to cover arbitrary Japanese track titles. */
uint32_t yp3_utf8_next(const char **cursor);
int yp3_text_width(const char *text);
void yp3_draw_materia_cursor(Yp3Framebuffer *fb, int x, int y);
int yp3_draw_text(Yp3Framebuffer *fb, int x, int y, const char *text,
                  uint16_t color, int clip_x, int clip_w);
int yp3_draw_text_shadow(Yp3Framebuffer *fb, int x, int y, const char *text,
                         uint16_t color, int clip_x, int clip_w);
/* Reactor7 rendering style: 0 crisp binary, 1 soft alpha blend,
 * 2 thin binary (less crushed, some strokes may drop). */
void yp3_font_set_style(int style);
int yp3_font_load_bdf(const char *path);
void yp3_font_clear_bdf(void);
size_t yp3_font_bdf_glyph_count(void);
size_t yp3_font_builtin_bytes(void);
size_t yp3_font_bdf_memory_bytes(void);

typedef struct {
    char title[96];
    char artist[64];
    char album[64];
    char path[384];
    int duration_ms;
    int loop_start_ms; /* BGMore sidecar; -1 when unavailable */
    int loop_end_ms;
    bool favorite;
} Yp3Track;

typedef enum {
    YP3_REPEAT_OFF = 0,
    YP3_REPEAT_ALL,
    YP3_REPEAT_ONE,
    YP3_REPEAT_BGMORE
} Yp3RepeatMode;

typedef struct {
#ifndef MATERIA_DEVICE
    Yp3Track tracks[YP3_MAX_TRACKS];
#endif
    int track_count;
    int current;
    int position_ms;
    bool playing;
    bool external_playback_clock;
    int volume;       /* 0..100 */
    int battery;      /* 0..100, simulated on PC */
    bool shuffle;
    Yp3RepeatMode repeat;
    uint32_t rng_state;
    int eq[YP3_EQ_BANDS]; /* -12..+12 dB, state only in the simulator */
} Yp3Player;

void yp3_player_init(Yp3Player *player);
int yp3_player_scan_directory(Yp3Player *player, const char *directory);
int yp3_player_add_demo_tracks(Yp3Player *player);
/* Track metadata is stable until another catalogue operation. */
const Yp3Track *yp3_player_track(const Yp3Player *player, int index);
bool yp3_player_is_favorite(const Yp3Player *player, int index);
void yp3_player_set_favorite(Yp3Player *player, int index, bool favorite);
size_t yp3_player_catalog_bytes(const Yp3Player *player);
int yp3_player_track_duration(const Yp3Player *player, int index);
const Yp3Track *yp3_player_current_track(const Yp3Player *player);
void yp3_player_play_index(Yp3Player *player, int index);
void yp3_player_toggle(Yp3Player *player);
void yp3_player_next(Yp3Player *player, bool automatic);
void yp3_player_previous(Yp3Player *player);
void yp3_player_seek(Yp3Player *player, int delta_ms);
void yp3_player_set_volume(Yp3Player *player, int volume);
void yp3_player_tick(Yp3Player *player, int elapsed_ms);
int yp3_player_playlist_permille(const Yp3Player *player);
int yp3_parse_wav_duration_ms(const char *path);
int yp3_read_metadata(Yp3Track *track);

/* Embedded album art, decoded once per track change into a bounded
 * RGB565 buffer.  The extractor understands ID3v2 APIC and ID3v2.2 PIC;
 * JPEG/PNG decoding is isolated in album_art.c so a device port can
 * replace it (for example with Rockbox's JPEG decoder or preconverted
 * SD-side art) without touching the UI. */
typedef struct {
    bool loaded;
    int width;
    int height;
    uint16_t pixels[YP3_ALBUM_ART_MAX_SIZE * YP3_ALBUM_ART_MAX_SIZE];
    char source_path[384];
    size_t encoded_bytes;
    size_t decoder_peak_bytes;
} Yp3AlbumArt;

void yp3_album_art_clear(Yp3AlbumArt *art);
int yp3_album_art_load_for_track(Yp3AlbumArt *art, const char *path);
int yp3_album_art_extract(const char *path, unsigned char **encoded,
                          size_t *encoded_size, char *mime,
                          size_t mime_size);
void yp3_album_art_draw(Yp3Framebuffer *fb, const Yp3AlbumArt *art,
                        int x, int y, int size);

/* Replaceable sprite sheet (.ysp).  Pixels are palette indexes; one
 * index is transparent.  The sheet is loaded from SD/host storage, not
 * baked into the firmware image. */
typedef struct {
    int frame_w;
    int frame_h;
    int frames_x;
    int frames_y;
    int palette_count;
    int transparent_index;
    uint16_t palette[64];
    uint8_t *pixels; /* host/simulator sheet */
    size_t pixel_bytes;
#ifdef MATERIA_DEVICE
    const uint16_t *row_offsets; /* frame-major 35-pixel rows */
    const uint16_t *span_words;  /* x, length, pre-swapped RGB565 pixels */
#endif
} Yp3SpriteSheet;

int yp3_sprite_load(Yp3SpriteSheet *sheet, const char *path);
void yp3_sprite_free(Yp3SpriteSheet *sheet);
void yp3_sprite_draw(Yp3Framebuffer *fb, const Yp3SpriteSheet *sheet,
                     int frame_x, int frame_y, int x, int y,
                     int draw_w, int draw_h);

typedef enum {
    YP3_BUTTON_NONE = 0,
    YP3_BUTTON_UP,
    YP3_BUTTON_DOWN,
    YP3_BUTTON_LEFT,
    YP3_BUTTON_RIGHT,
    YP3_BUTTON_CENTER,
    YP3_BUTTON_HOME, /* Up+Left chord on the real YP3 keymap */
    YP3_BUTTON_REPEAT /* Up+Right chord: cycle repeat mode */
} Yp3Button;

typedef enum {
    YP3_SCREEN_MENU = 0,
    YP3_SCREEN_NOW_PLAYING,
    YP3_SCREEN_MUSIC,
    YP3_SCREEN_PLAYLIST,
    YP3_SCREEN_FAVORITES,
    YP3_SCREEN_EQUALIZER,
    YP3_SCREEN_SOUND_MODE,
    YP3_SCREEN_BLUETOOTH,
    YP3_SCREEN_EXTRAS,
    YP3_SCREEN_FEATURE,
    YP3_SCREEN_CONFIG,
    YP3_SCREEN_IDLE
} Yp3Screen;

typedef enum {YP3_SOUND_NORMAL=0,YP3_SOUND_8BIT,YP3_SOUND_16BIT,YP3_SOUND_PS1,YP3_SOUND_AM,YP3_SOUND_FM,YP3_SOUND_CASSETTE,YP3_SOUND_REGALIA} Yp3SoundMode;
typedef struct {Yp3SoundMode mode,previous_mode;int intensity,crossfade,hold_l,hold_r,low_l,low_r,delay_index;int16_t delay_l[256],delay_r[256];uint32_t noise_state,frame_counter;uint64_t processed_frames;} Yp3Dsp;
const char *yp3_sound_mode_name(Yp3SoundMode mode);
void yp3_dsp_init(Yp3Dsp *dsp);
void yp3_dsp_set_mode(Yp3Dsp *dsp,Yp3SoundMode mode,int intensity);
void yp3_dsp_process(Yp3Dsp *dsp,int16_t *pcm,int frames,int channels);
typedef struct {
    Yp3Framebuffer fb;
    Yp3Player player;
    Yp3AlbumArt album_art;
    int album_art_size;
    int font_style;
    bool icons_mono;
    Yp3SpriteSheet sprite;
    bool sprite_loaded;

    Yp3Screen screen;
    Yp3Screen screen_before_idle;
    int menu_index;
    int list_index;
    int list_scroll;
    int eq_index;
    int config_index;
    int bluetooth_index;
    int sound_index;
    Yp3Dsp dsp;
    bool bluetooth_enabled;
    bool bluetooth_connected;
    bool bluetooth_scanning;
    int bluetooth_connected_device; /* index into device list, -1 none */
    unsigned bluetooth_paired_mask;
    bool bluetooth_discovered; /* scan has revealed nearby devices */
    /* Real stack bridge (device): filled/polled by materia_device.c.
     * Simulator leaves bluetooth_real false and uses sample data. */
    bool bluetooth_real;
    int bluetooth_device_count;
    struct { char name[32]; char addr[18]; uint8_t state; }
        bluetooth_devices[8]; /* state: 0 NEW, 1 PAIRED, 2 LINK */
    int bluetooth_request; /* 0 none 1 power 2 scan 3 connect 4 disconnect 5 forget */
    int bluetooth_request_device;
    char bluetooth_status[28];
    int bluetooth_battery; /* percent, -1 unknown */
    int extras_index;
    int feature_index;
    int fm_frequency_x10;
    int fm_preset;
    bool recording;
    int record_source; /* 0 mic, 1 FM */
    int record_format; /* 0 WAV, 1 MP3 */
    int backlight_level;
    int charge_limit;
    bool alarm_enabled;
    int alarm_hour;
    int alarm_minute;

    bool character_enabled;
    bool character_front_only;
    bool sfx_enabled;
    int animation_level; /* 0 low, 1 normal */
    int idle_timeout_ms;
    int idle_ms;
    uint32_t time_ms;
    uint32_t last_input_ms;
    bool debug_overlay;
    int render_us;
    int fps;

    /* Wandering character state.  Coordinates are the sprite's
     * top-left corner inside the current screen's reserved field. */
    int char_x;
    int char_y;
    int char_target_x;
    int char_target_y;
    int char_direction; /* 0 down, 1 left, 2 right, 3 up */
    int char_frame;
    int char_step_ms;
    int char_pause_ms;
    uint32_t char_rng;

    char status[64];
    int status_until_ms;
    bool dirty;
    bool quit_requested;
    int pending_sfx; /* materia-ui: 1 cursor, 2 confirm, 3 cancel, 4 error,
                      5 modal-open, 6 save, 7 toast, 8 toggle-on, 9 toggle-off */
} Yp3App;

void yp3_app_init(Yp3App *app);
void yp3_app_free(Yp3App *app);
void yp3_app_button(Yp3App *app, Yp3Button button, bool long_press);
void yp3_app_tick(Yp3App *app, int elapsed_ms);
void yp3_app_render(Yp3App *app);
void yp3_app_render_region(Yp3App *app, Yp3Rect region);
void yp3_app_set_screen(Yp3App *app, Yp3Screen screen);
int yp3_app_save_config(const Yp3App *app, const char *path);
int yp3_app_load_config(Yp3App *app, const char *path);
size_t yp3_app_core_state_bytes(void);

typedef struct {
    size_t framebuffer_bytes;
    size_t core_state_bytes;
    size_t track_metadata_bytes;
    size_t builtin_font_bytes;
    size_t bdf_font_bytes;
    size_t sprite_bytes;
    size_t album_art_buffer_bytes;
    size_t album_art_encoded_bytes;
    size_t album_decoder_peak_bytes;
} Yp3MemoryStats;

void yp3_app_memory_stats(const Yp3App *app, Yp3MemoryStats *stats);

#ifdef __cplusplus
}
#endif

#endif
