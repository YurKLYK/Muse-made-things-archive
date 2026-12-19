#define _POSIX_C_SOURCE 200809L
/* PC simulator front-end for the YP3 FFVII-style player.
 *
 * Linux uses X11 directly; Windows uses Win32/GDI.  Neither path needs
 * SDL, React or a browser engine.  The portable UI core is in app.c.
 */
#include "yp3ff7.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#else
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#endif

typedef struct {
    const char *music;
    const char *sprite;
    const char *font_bdf;
    const char *config;
    const char *screenshot;
    const char *screen;
    const char *keys;
    const char *log_path;
    bool headless;
    bool scan_only;
    bool memory_report;
    bool dsp_benchmark;
    const char *render_in;
    const char *render_out;
    int sound_mode;
    int sound_intensity;
    bool debug;
    bool playing;
    bool config_explicit;
    int scale;
    int battery;
    int volume;
    int position_ms;
    int tick_ms;
} Options;

static FILE *log_file;

#include <stdarg.h>
static void sim_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    if (log_file) {
        va_start(ap, fmt);
        vfprintf(log_file, fmt, ap);
        va_end(ap);
        fflush(log_file);
    }
}

static long long now_ms(void)
{
#ifdef _WIN32
    return (long long)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
#endif
}

static void sleep_ms(int ms)
{
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

static bool file_exists(const char *path)
{
    struct stat st;
    return path && stat(path, &st) == 0;
}

/* ------------------------------------------------------------------ */
/* Audio backend                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    int track_index;
    bool playing;
    bool paused;
    int volume;
    int last_position_ms;
    long long last_sync_ms;
#ifdef _WIN32
    bool opened;
    char current_path[384];
#else
    pid_t pid;
#endif
} AudioBackend;

static void audio_init(AudioBackend *audio)
{
    memset(audio, 0, sizeof(*audio));
    audio->track_index = -1;
    audio->volume = -1;
#ifndef _WIN32
    audio->pid = -1;
#endif
}

static void audio_stop(AudioBackend *audio)
{
#ifdef _WIN32
    if (audio->opened) {
        mciSendStringA("stop yp3music", NULL, 0, NULL);
        mciSendStringA("close yp3music", NULL, 0, NULL);
        audio->opened = false;
    }
#else
    if (audio->pid > 0) {
        kill(audio->pid, SIGTERM);
        waitpid(audio->pid, NULL, 0);
        audio->pid = -1;
    }
#endif
    audio->playing = false;
    audio->paused = false;
}

static void audio_start(AudioBackend *audio, const Yp3App *app)
{
    const Yp3Track *track = yp3_player_current_track(&app->player);
    audio_stop(audio);
    if (!track || !file_exists(track->path))
        return;
#ifdef _WIN32
    {
        char command[640];
        snprintf(command, sizeof(command),
                 "open \"%s\" type mpegvideo alias yp3music", track->path);
        if (mciSendStringA(command, NULL, 0, NULL) != 0)
            return;
        audio->opened = true;
        snprintf(audio->current_path, sizeof(audio->current_path), "%s", track->path);
        snprintf(command, sizeof(command), "seek yp3music to %d",
                 app->player.position_ms);
        mciSendStringA(command, NULL, 0, NULL);
        snprintf(command, sizeof(command), "setaudio yp3music volume to %d",
                 app->player.volume * 10);
        mciSendStringA(command, NULL, 0, NULL);
        mciSendStringA("play yp3music", NULL, 0, NULL);
    }
#else
    {
        pid_t pid = fork();
        if (pid == 0) {
            char volume[16];
            char seek[32];
            snprintf(volume, sizeof(volume), "%d", app->player.volume);
            snprintf(seek, sizeof(seek), "%.3f", app->player.position_ms / 1000.0);
            /* ffplay is only the PC simulator's audible output.  The
             * device build uses Rockbox codecs; if ffplay is absent,
             * playback state still advances silently. */
            execlp("ffplay", "ffplay", "-nodisp", "-autoexit",
                   "-loglevel", "error", "-volume", volume,
                   "-ss", seek, track->path, (char *)NULL);
            _exit(127);
        }
        if (pid < 0)
            return;
        audio->pid = pid;
    }
#endif
    audio->track_index = app->player.current;
    audio->playing = true;
    audio->paused = false;
    audio->volume = app->player.volume;
    audio->last_position_ms = app->player.position_ms;
    audio->last_sync_ms = now_ms();
}

static void audio_sync(AudioBackend *audio, const Yp3App *app, bool force)
{
    const Yp3Track *track = yp3_player_current_track(&app->player);
    long long now = now_ms();
    int expected;
    if (!app->player.playing || !track) {
        if (audio->playing && !audio->paused) {
#ifdef _WIN32
            if (audio->opened)
                mciSendStringA("pause yp3music", NULL, 0, NULL);
#else
            if (audio->pid > 0)
                kill(audio->pid, SIGSTOP);
#endif
            audio->paused = true;
        }
        return;
    }
    expected = audio->last_position_ms + (int)(now - audio->last_sync_ms);
    if (force || !audio->playing || audio->track_index != app->player.current ||
        audio->volume != app->player.volume ||
        abs(app->player.position_ms - expected) > 500) {
        audio_start(audio, app);
        return;
    }
    if (audio->paused) {
#ifdef _WIN32
        if (audio->opened)
            mciSendStringA("resume yp3music", NULL, 0, NULL);
#else
        if (audio->pid > 0)
            kill(audio->pid, SIGCONT);
#endif
        audio->paused = false;
        audio->last_position_ms = app->player.position_ms;
        audio->last_sync_ms = now;
    }
#ifndef _WIN32
    if (audio->pid > 0) {
        int status;
        pid_t done = waitpid(audio->pid, &status, WNOHANG);
        if (done == audio->pid) {
            audio->pid = -1;
            audio->playing = false;
        }
    }
#endif
}

/* ------------------------------------------------------------------ */
/* Shared simulator setup                                              */
/* ------------------------------------------------------------------ */

static Yp3Screen screen_from_name(const char *name)
{
    if (!name || strcmp(name, "menu") == 0) return YP3_SCREEN_MENU;
    if (strcmp(name, "now") == 0 || strcmp(name, "now-playing") == 0)
        return YP3_SCREEN_NOW_PLAYING;
    if (strcmp(name, "music") == 0) return YP3_SCREEN_MUSIC;
    if (strcmp(name, "playlist") == 0) return YP3_SCREEN_PLAYLIST;
    if (strcmp(name, "favorites") == 0) return YP3_SCREEN_FAVORITES;
    if (strcmp(name, "eq") == 0 || strcmp(name, "equalizer") == 0)
        return YP3_SCREEN_EQUALIZER;
    if (strcmp(name, "sound") == 0) return YP3_SCREEN_SOUND_MODE;
    if (strcmp(name, "bluetooth") == 0) return YP3_SCREEN_BLUETOOTH;
    if (strcmp(name, "extras") == 0) return YP3_SCREEN_EXTRAS;
    if (strcmp(name, "feature") == 0) return YP3_SCREEN_FEATURE;
    if (strcmp(name, "config") == 0) return YP3_SCREEN_CONFIG;
    if (strcmp(name, "idle") == 0) return YP3_SCREEN_IDLE;
    return YP3_SCREEN_MENU;
}

static const char *screen_name(Yp3Screen screen)
{
    switch (screen) {
    case YP3_SCREEN_MENU: return "menu";
    case YP3_SCREEN_NOW_PLAYING: return "now-playing";
    case YP3_SCREEN_MUSIC: return "music";
    case YP3_SCREEN_PLAYLIST: return "playlist";
    case YP3_SCREEN_FAVORITES: return "favorites";
    case YP3_SCREEN_EQUALIZER: return "equalizer";
    case YP3_SCREEN_SOUND_MODE: return "sound-mode";
    case YP3_SCREEN_BLUETOOTH: return "bluetooth";
    case YP3_SCREEN_EXTRAS: return "extras";
    case YP3_SCREEN_FEATURE: return "feature";
    case YP3_SCREEN_CONFIG: return "config";
    case YP3_SCREEN_IDLE: return "idle";
    }
    return "menu";
}

static void setup_app(Yp3App *app, const Options *opt)
{
    int added;
    yp3_app_init(app);
    if (opt->music) {
        added = yp3_player_scan_directory(&app->player, opt->music);
        sim_log("music: %s -> %d track(s)\n", opt->music, added);
        if (added <= 0) {
            sim_log("music: no tracks found, using demo catalogue\n");
            yp3_player_add_demo_tracks(&app->player);
        }
    } else if (file_exists("assets/demo")) {
        added = yp3_player_scan_directory(&app->player, "assets/demo");
        sim_log("music: assets/demo -> %d track(s)\n", added);
        if (added <= 0)
            yp3_player_add_demo_tracks(&app->player);
    } else {
        yp3_player_add_demo_tracks(&app->player);
        sim_log("music: demo catalogue (assets/demo not found)\n");
    }

    if (opt->sprite && yp3_sprite_load(&app->sprite, opt->sprite) == 0) {
        app->sprite_loaded = true;
        sim_log("sprite: %s (%dx%d, %dx%d frames)\n", opt->sprite,
                app->sprite.frame_w, app->sprite.frame_h,
                app->sprite.frames_x, app->sprite.frames_y);
    } else {
        sim_log("sprite: %s not loaded, using fallback character\n",
                opt->sprite ? opt->sprite : "(none)");
    }

    if (opt->font_bdf && strcmp(opt->font_bdf, "none") != 0) {
        if (yp3_font_load_bdf(opt->font_bdf) == 0)
            sim_log("font: %s (%u BDF glyphs)\n", opt->font_bdf,
                    (unsigned)yp3_font_bdf_glyph_count());
        else
            sim_log("font: failed to load %s\n", opt->font_bdf);
    }

    if (opt->config)
        yp3_app_load_config(app, opt->config);
    if (opt->battery >= 0)
        app->player.battery = opt->battery > 100 ? 100 : opt->battery;
    if (opt->volume >= 0)
        yp3_player_set_volume(&app->player, opt->volume);
    if (opt->position_ms > 0)
        app->player.position_ms = opt->position_ms;
    app->player.playing = opt->playing;
    app->debug_overlay = opt->debug;
    yp3_app_set_screen(app, screen_from_name(opt->screen));
}

static void print_state(const Yp3App *app)
{
    const Yp3Track *track = yp3_player_current_track(&app->player);
    printf("screen=%s tracks=%d current=%d playing=%d position_ms=%d "
           "volume=%d battery=%d dirty=%dx%d pixels=%u\n",
           screen_name(app->screen), app->player.track_count,
           app->player.current, app->player.playing ? 1 : 0,
           app->player.position_ms, app->player.volume,
           app->player.battery, app->fb.dirty.w, app->fb.dirty.h,
           app->fb.pixels_written);
    if (track)
        printf("track=%s | %s | %s | %d ms | %s\n", track->title,
               track->artist, track->album, track->duration_ms, track->path);
}

static void print_memory_report(Yp3App *app)
{
    Yp3MemoryStats stats;
    yp3_app_set_screen(app, YP3_SCREEN_NOW_PLAYING);
    yp3_app_render(app);
    yp3_app_memory_stats(app, &stats);
    printf("memory.framebuffer_bytes=%u\n", (unsigned)stats.framebuffer_bytes);
    printf("memory.core_state_bytes=%u\n", (unsigned)stats.core_state_bytes);
    printf("memory.track_metadata_bytes=%u\n", (unsigned)stats.track_metadata_bytes);
    printf("memory.builtin_font_bytes=%u\n", (unsigned)stats.builtin_font_bytes);
    printf("memory.bdf_font_bytes=%u\n", (unsigned)stats.bdf_font_bytes);
    printf("memory.sprite_bytes=%u\n", (unsigned)stats.sprite_bytes);
    printf("memory.album_art_buffer_bytes=%u\n", (unsigned)stats.album_art_buffer_bytes);
    printf("memory.album_art_encoded_bytes=%u\n", (unsigned)stats.album_art_encoded_bytes);
    printf("memory.album_decoder_peak_bytes=%u\n", (unsigned)stats.album_decoder_peak_bytes);
    printf("album_art.loaded=%d\n", app->album_art.loaded ? 1 : 0);
    printf("album_art.width=%d\n", app->album_art.width);
    printf("album_art.height=%d\n", app->album_art.height);
}

static int run_headless(Yp3App *app, const Options *opt)
{
    const char *keys = opt->keys ? opt->keys : "";
    size_t i;
    int elapsed;
    for (i = 0; keys[i]; i++) {
        Yp3Button button = YP3_BUTTON_NONE;
        bool long_press = keys[i] >= 'a' && keys[i] <= 'z';
        switch (keys[i]) {
        case 'U': case 'u': button = YP3_BUTTON_UP; break;
        case 'D': case 'd': button = YP3_BUTTON_DOWN; break;
        case 'L': case 'l': button = YP3_BUTTON_LEFT; break;
        case 'R': case 'r': button = YP3_BUTTON_RIGHT; break;
        case 'C': case 'c': button = YP3_BUTTON_CENTER; break;
        case 'H': case 'h': button = YP3_BUTTON_HOME; break;
        default: break;
        }
        if (button != YP3_BUTTON_NONE) {
            yp3_app_button(app, button, long_press);
            yp3_app_tick(app, 120);
        }
    }
    for (elapsed = 0; elapsed < opt->tick_ms; elapsed += 16)
        yp3_app_tick(app, 16);
    yp3_app_render(app);
    if (opt->screenshot) {
        if (yp3_fb_write_bmp(&app->fb, opt->screenshot, opt->scale) != 0) {
            fprintf(stderr, "failed to write screenshot: %s\n", opt->screenshot);
            return 1;
        }
        sim_log("screenshot: %s\n", opt->screenshot);
    }
    print_state(app);
    return 0;
}

/* ------------------------------------------------------------------ */
/* GUI input state                                                     */
/* ------------------------------------------------------------------ */

typedef struct {
    Yp3Button held;
    long long pressed_ms;
    long long last_repeat_ms;
    bool long_sent;
    bool repeated;
    bool up_held;
    bool left_held;
    bool chord_sent;
} InputState;

static void input_press(Yp3App *app, InputState *input, Yp3Button button)
{
    if (button == YP3_BUTTON_UP) input->up_held = true;
    if (button == YP3_BUTTON_LEFT) input->left_held = true;
    if (input->up_held && input->left_held && !input->chord_sent) {
        input->chord_sent = true;
        input->held = YP3_BUTTON_NONE;
        yp3_app_button(app, YP3_BUTTON_HOME, false);
        return;
    }
    if (input->held != YP3_BUTTON_NONE)
        return;
    input->held = button;
    input->pressed_ms = now_ms();
    input->last_repeat_ms = input->pressed_ms;
    input->long_sent = false;
    input->repeated = false;
}

static void input_release(Yp3App *app, InputState *input, Yp3Button button)
{
    long long duration;
    if (button == YP3_BUTTON_UP) input->up_held = false;
    if (button == YP3_BUTTON_LEFT) input->left_held = false;
    if (!input->up_held && !input->left_held)
        input->chord_sent = false;
    if (input->held != button)
        return;
    duration = now_ms() - input->pressed_ms;
    if (!input->long_sent && !input->repeated)
        yp3_app_button(app, button, duration >= 550);
    input->held = YP3_BUTTON_NONE;
}

static void input_tick(Yp3App *app, InputState *input)
{
    long long now;
    if (input->held == YP3_BUTTON_NONE)
        return;
    now = now_ms();
    if (!input->long_sent && now - input->pressed_ms >= 550 &&
        input->held == YP3_BUTTON_CENTER) {
        yp3_app_button(app, input->held, true);
        input->long_sent = true;
        return;
    }
    if (input->held != YP3_BUTTON_CENTER &&
        now - input->pressed_ms >= 400 &&
        now - input->last_repeat_ms >= 140) {
        /* Direction holds repeat.  In Now Playing, Left/Right repeat
         * is interpreted by the app as seek through long-press events
         * only once; repeated short events keep volume/list movement
         * responsive without inventing extra physical buttons. */
        if (app->screen == YP3_SCREEN_NOW_PLAYING &&
            (input->held == YP3_BUTTON_LEFT || input->held == YP3_BUTTON_RIGHT)) {
            if (!input->long_sent) {
                yp3_app_button(app, input->held, true);
                input->long_sent = true;
            }
        } else {
            yp3_app_button(app, input->held, false);
            input->repeated = true;
        }
        input->last_repeat_ms = now;
    }
}

static void consume_sfx(Yp3App *app)
{
    static const char *names[] = {
        "", "cursor", "confirm", "cancel", "error", "modal-open",
        "save", "toast", "toggle-on", "toggle-off"
    };
    char path[128];
    if (app->pending_sfx < 1 || app->pending_sfx > 9) {
        app->pending_sfx = 0;
        return;
    }
    snprintf(path, sizeof(path), "assets/sounds/%s.mp3", names[app->pending_sfx]);
    sim_log("sfx: %s\n", names[app->pending_sfx]);
#ifdef _WIN32
    {
        char command[256];
        mciSendStringA("close yp3sfx", NULL, 0, NULL);
        snprintf(command, sizeof(command),
                 "open \"%s\" type mpegvideo alias yp3sfx", path);
        if (mciSendStringA(command, NULL, 0, NULL) == 0) {
            /* materia-ui's default master volume is 0.38. */
            mciSendStringA("setaudio yp3sfx volume to 380", NULL, 0, NULL);
            mciSendStringA("play yp3sfx", NULL, 0, NULL);
        }
    }
#else
    {
        pid_t pid = fork();
        if (pid == 0) {
            execlp("ffplay", "ffplay", "-nodisp", "-autoexit",
                   "-loglevel", "error", "-volume", "38", path,
                   (char *)NULL);
            _exit(127);
        }
    }
#endif
    app->pending_sfx = 0;
}

/* ------------------------------------------------------------------ */
/* X11 front-end                                                       */
/* ------------------------------------------------------------------ */

#ifndef _WIN32
static int run_gui_x11(Yp3App *app, const Options *opt)
{
    Display *display = XOpenDisplay(NULL);
    Window window;
    GC gc;
    XImage *image;
    uint32_t *pixels;
    Atom wm_delete;
    InputState input;
    AudioBackend audio;
    bool running = true;
    long long last_ms, fps_window_start;
    int frames = 0;
    int width = YP3_LCD_WIDTH * opt->scale;
    int height = YP3_LCD_HEIGHT * opt->scale;

    if (!display) {
        fprintf(stderr, "cannot open X11 display; use --headless\n");
        return 1;
    }
    window = XCreateSimpleWindow(display, DefaultRootWindow(display),
                                 100, 100, (unsigned)width, (unsigned)height,
                                 1, BlackPixel(display, DefaultScreen(display)),
                                 BlackPixel(display, DefaultScreen(display)));
    XStoreName(display, window, "YP3 FFVII Player Simulator (crisp text)");
    XSelectInput(display, window,
                 ExposureMask | KeyPressMask | KeyReleaseMask | StructureNotifyMask);
    wm_delete = XInternAtom(display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(display, window, &wm_delete, 1);
    XMapWindow(display, window);
    gc = XCreateGC(display, window, 0, NULL);
    pixels = (uint32_t *)calloc((size_t)width * (size_t)height, sizeof(uint32_t));
    image = XCreateImage(display, DefaultVisual(display, DefaultScreen(display)),
                         24, ZPixmap, 0, (char *)pixels, (unsigned)width,
                         (unsigned)height, 32, 0);
    if (!pixels || !image) {
        fprintf(stderr, "failed to allocate X11 image\n");
        return 1;
    }
    memset(&input, 0, sizeof(input));
    audio_init(&audio);
    last_ms = now_ms();
    fps_window_start = last_ms;

    while (running && !app->quit_requested) {
        long long now = now_ms();
        int elapsed = (int)(now - last_ms);
        if (elapsed > 0) {
            yp3_app_tick(app, elapsed);
            last_ms = now;
        }
        input_tick(app, &input);
        audio_sync(&audio, app, false);
        consume_sfx(app);

        while (XPending(display) > 0) {
            XEvent event;
            XNextEvent(display, &event);
            if (event.type == ClientMessage &&
                (Atom)event.xclient.data.l[0] == wm_delete) {
                running = false;
            } else if (event.type == KeyPress || event.type == KeyRelease) {
                KeySym sym = XLookupKeysym(&event.xkey, 0);
                Yp3Button button = YP3_BUTTON_NONE;
                bool press = event.type == KeyPress;
                switch (sym) {
                case XK_Up: button = YP3_BUTTON_UP; break;
                case XK_Down: button = YP3_BUTTON_DOWN; break;
                case XK_Left: button = YP3_BUTTON_LEFT; break;
                case XK_Right: button = YP3_BUTTON_RIGHT; break;
                case XK_Return:
                case XK_KP_Enter:
                case XK_space: button = YP3_BUTTON_CENTER; break;
                case XK_h:
                case XK_H:
                case XK_Escape:
                    if (press) yp3_app_button(app, YP3_BUTTON_HOME, false);
                    break;
                case XK_q:
                case XK_Q:
                    if (press) running = false;
                    break;
                case XK_F1:
                    if (press) app->debug_overlay = !app->debug_overlay;
                    break;
                case XK_F2:
                    if (press) {
                        yp3_app_render(app);
                        yp3_fb_write_bmp(&app->fb, "screenshot.bmp", opt->scale);
                        sim_log("screenshot: screenshot.bmp\n");
                    }
                    break;
                case XK_bracketleft:
                    if (press && app->player.battery > 0) app->player.battery--;
                    break;
                case XK_bracketright:
                    if (press && app->player.battery < 100) app->player.battery++;
                    break;
                default: break;
                }
                if (button != YP3_BUTTON_NONE) {
                    if (press) input_press(app, &input, button);
                    else input_release(app, &input, button);
                    audio_sync(&audio, app, false);
                }
                app->dirty = true;
            } else if (event.type == Expose) {
                app->dirty = true;
            }
        }

        if (app->dirty) {
            long long render_start = now_ms();
            int x, y, sx, sy;
            yp3_app_render(app);
            for (y = 0; y < YP3_LCD_HEIGHT; y++) {
                for (x = 0; x < YP3_LCD_WIDTH; x++) {
                    uint16_t c = app->fb.px[y * YP3_LCD_WIDTH + x];
                    uint32_t r = ((c >> 11) & 31) * 255 / 31;
                    uint32_t g = ((c >> 5) & 63) * 255 / 63;
                    uint32_t b = (c & 31) * 255 / 31;
                    uint32_t rgb = (r << 16) | (g << 8) | b;
                    for (sy = 0; sy < opt->scale; sy++)
                        for (sx = 0; sx < opt->scale; sx++)
                            pixels[(y * opt->scale + sy) * width +
                                   x * opt->scale + sx] = rgb;
                }
            }
            XPutImage(display, window, gc, image, 0, 0, 0, 0,
                      (unsigned)width, (unsigned)height);
            XFlush(display);
            app->render_us = (int)((now_ms() - render_start) * 1000);
            frames++;
            if (now - fps_window_start >= 1000) {
                app->fps = frames;
                frames = 0;
                fps_window_start = now;
            }
        }
        sleep_ms(8);
    }
    audio_stop(&audio);
    XDestroyImage(image);
    XFreeGC(display, gc);
    XDestroyWindow(display, window);
    XCloseDisplay(display);
    return 0;
}
#endif

/* ------------------------------------------------------------------ */
/* Win32 front-end                                                     */
/* ------------------------------------------------------------------ */

#ifdef _WIN32
typedef struct {
    Yp3App *app;
    const Options *opt;
    InputState input;
    bool running;
} WinState;

static Yp3Button win_button(WPARAM key)
{
    switch (key) {
    case VK_UP: return YP3_BUTTON_UP;
    case VK_DOWN: return YP3_BUTTON_DOWN;
    case VK_LEFT: return YP3_BUTTON_LEFT;
    case VK_RIGHT: return YP3_BUTTON_RIGHT;
    case VK_RETURN:
    case VK_SPACE: return YP3_BUTTON_CENTER;
    default: return YP3_BUTTON_NONE;
    }
}

static LRESULT CALLBACK win_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    WinState *state = (WinState *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (msg == WM_NCCREATE) {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lparam;
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return DefWindowProcA(hwnd, msg, wparam, lparam);
    }
    if (!state)
        return DefWindowProcA(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_CLOSE:
    case WM_DESTROY:
        state->running = false;
        PostQuitMessage(0);
        return 0;
    case WM_KEYDOWN: {
        Yp3Button button = win_button(wparam);
        if (button != YP3_BUTTON_NONE)
            input_press(state->app, &state->input, button);
        else if (wparam == 'H' || wparam == VK_ESCAPE)
            yp3_app_button(state->app, YP3_BUTTON_HOME, false);
        else if (wparam == 'Q')
            state->running = false;
        else if (wparam == VK_F1)
            state->app->debug_overlay = !state->app->debug_overlay;
        else if (wparam == VK_F2) {
            yp3_app_render(state->app);
            yp3_fb_write_bmp(&state->app->fb, "screenshot.bmp", state->opt->scale);
        } else if (wparam == VK_OEM_4 && state->app->player.battery > 0)
            state->app->player.battery--;
        else if (wparam == VK_OEM_6 && state->app->player.battery < 100)
            state->app->player.battery++;
        state->app->dirty = true;
        return 0;
    }
    case WM_KEYUP: {
        Yp3Button button = win_button(wparam);
        if (button != YP3_BUTTON_NONE)
            input_release(state->app, &state->input, button);
        state->app->dirty = true;
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        BITMAPINFO info;
        uint32_t *pixels;
        int width = YP3_LCD_WIDTH * state->opt->scale;
        int height = YP3_LCD_HEIGHT * state->opt->scale;
        int x, y, sx, sy;
        pixels = (uint32_t *)calloc((size_t)width * (size_t)height, sizeof(uint32_t));
        if (pixels) {
            for (y = 0; y < YP3_LCD_HEIGHT; y++) {
                for (x = 0; x < YP3_LCD_WIDTH; x++) {
                    uint16_t c = state->app->fb.px[y * YP3_LCD_WIDTH + x];
                    uint32_t r = ((c >> 11) & 31) * 255 / 31;
                    uint32_t g = ((c >> 5) & 63) * 255 / 63;
                    uint32_t b = (c & 31) * 255 / 31;
                    uint32_t rgb = (r << 16) | (g << 8) | b;
                    for (sy = 0; sy < state->opt->scale; sy++)
                        for (sx = 0; sx < state->opt->scale; sx++)
                            pixels[((height - 1) - (y * state->opt->scale + sy)) * width +
                                   x * state->opt->scale + sx] = rgb;
                }
            }
            memset(&info, 0, sizeof(info));
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = width;
            info.bmiHeader.biHeight = height;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            SetDIBitsToDevice(dc, 0, 0, (DWORD)width, (DWORD)height,
                              0, 0, 0, (DWORD)height, pixels, &info,
                              DIB_RGB_COLORS);
            free(pixels);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    default:
        return DefWindowProcA(hwnd, msg, wparam, lparam);
    }
}

static void enable_dpi_awareness(void)
{
    /* Without this, Windows bitmap-scales the whole window at 125%/150%
     * display scaling and the pixel font looks blurred.  Resolve the API
     * dynamically so older Windows versions still run. */
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (user32) {
        typedef BOOL (WINAPI *SetContextFn)(HANDLE);
        SetContextFn set_context = (SetContextFn)(void *)
            GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if (set_context &&
            set_context((HANDLE)(LONG_PTR)-4)) /* PER_MONITOR_AWARE_V2 */
            return;
    }
    {
        HMODULE shcore = LoadLibraryA("shcore.dll");
        if (shcore) {
            typedef HRESULT (WINAPI *SetAwarenessFn)(int);
            SetAwarenessFn set_awareness = (SetAwarenessFn)(void *)
                GetProcAddress(shcore, "SetProcessDpiAwareness");
            if (set_awareness)
                set_awareness(2); /* PROCESS_PER_MONITOR_DPI_AWARE */
            FreeLibrary(shcore);
            return;
        }
    }
    SetProcessDPIAware();
}

static int run_gui_win32(Yp3App *app, const Options *opt)
{
    WNDCLASSA wc;
    HWND hwnd;
    WinState state;
    AudioBackend audio;
    long long last_ms;
    int width = YP3_LCD_WIDTH * opt->scale;
    int height = YP3_LCD_HEIGHT * opt->scale;
    RECT rect = {0, 0, width, height};
    enable_dpi_awareness();
    memset(&state, 0, sizeof(state));
    state.app = app;
    state.opt = opt;
    state.running = true;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = win_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "Yp3Ff7Simulator";
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    RegisterClassA(&wc);
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    hwnd = CreateWindowExA(0, wc.lpszClassName, "YP3 FFVII Player Simulator (crisp text)",
                           WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                           rect.right - rect.left, rect.bottom - rect.top,
                           NULL, NULL, wc.hInstance, &state);
    if (!hwnd)
        return 1;
    ShowWindow(hwnd, SW_SHOW);
    audio_init(&audio);
    last_ms = now_ms();
    while (state.running) {
        MSG msg;
        long long now;
        int elapsed;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        now = now_ms();
        elapsed = (int)(now - last_ms);
        if (elapsed > 0) {
            yp3_app_tick(app, elapsed);
            last_ms = now;
        }
        input_tick(app, &state.input);
        audio_sync(&audio, app, false);
        consume_sfx(app);
        if (app->dirty) {
            long long start = now_ms();
            yp3_app_render(app);
            app->render_us = (int)((now_ms() - start) * 1000);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        sleep_ms(8);
    }
    audio_stop(&audio);
    DestroyWindow(hwnd);
    return 0;
}
#endif


static int sound_mode_from_name(const char *name){
 int i;for(i=0;i<8;i++)if(strcmp(name,yp3_sound_mode_name((Yp3SoundMode)i))==0)return i;
 if(strcmp(name,"8bit")==0)return 1;
 if(strcmp(name,"16bit")==0)return 2;
 if(strcmp(name,"ps1")==0)return 3;
 if(strcmp(name,"am")==0)return 4;
 if(strcmp(name,"fm")==0)return 5;
 if(strcmp(name,"cassette")==0)return 6;
 if(strcmp(name,"regalia")==0)return 7;
 return atoi(name);}
static uint32_t get32le(const unsigned char*p){return p[0]|p[1]<<8|p[2]<<16|(uint32_t)p[3]<<24;}
static int render_effect_wav(const Options*opt){
 FILE*in=fopen(opt->render_in,"rb"),*out;unsigned char h[44];long size;int channels,rate,bits;
 if(!in||fread(h,1,44,in)!=44||memcmp(h,"RIFF",4)||memcmp(h+8,"WAVE",4)){if(in)fclose(in);fprintf(stderr,"PCM16 WAV required\n");return 1;}
 channels=h[22]|h[23]<<8;rate=(int)get32le(h+24);bits=h[34]|h[35]<<8;
 if(bits!=16||channels<1||channels>2){fclose(in);fprintf(stderr,"PCM16 mono/stereo WAV required\n");return 1;}
 /* Walk RIFF chunks so LIST INFO metadata before data is handled. */
 {long pos=12;size=0;while(1){unsigned char ch[8];long chunk;if(fseek(in,pos,SEEK_SET)||fread(ch,1,8,in)!=8)break;chunk=(long)get32le(ch+4);if(!memcmp(ch,"data",4)){size=chunk;fseek(in,pos+8,SEEK_SET);break;}pos+=8+chunk+(chunk&1);}if(!size){fclose(in);fprintf(stderr,"WAV data chunk not found\n");return 1;}}
 {uint32_t riff=36+(uint32_t)size;h[4]=riff;h[5]=riff>>8;h[6]=riff>>16;h[7]=riff>>24;h[40]=size;h[41]=size>>8;h[42]=size>>16;h[43]=size>>24;}
 out=fopen(opt->render_out,"wb");if(!out){fclose(in);return 1;}
 fwrite(h,1,44,out);{Yp3Dsp dsp;int16_t buf[2048];long done=0;yp3_dsp_init(&dsp);yp3_dsp_set_mode(&dsp,(Yp3SoundMode)opt->sound_mode,opt->sound_intensity);dsp.crossfade=0;
 while(done<size){size_t want=sizeof(buf);size_t got;if(done+(long)want>size)want=(size_t)(size-done);got=fread(buf,1,want,in);if(!got)break;yp3_dsp_process(&dsp,buf,(int)(got/(2*channels)),channels);fwrite(buf,1,got,out);done+=(long)got;}}
 fclose(in);fclose(out);printf("rendered %s mode=%s intensity=%d rate=%d channels=%d\n",opt->render_out,yp3_sound_mode_name((Yp3SoundMode)opt->sound_mode),opt->sound_intensity,rate,channels);return 0;}
static int dsp_benchmark(void){int m;for(m=0;m<8;m++){Yp3Dsp d;static int16_t buf[8192];int i;long long t;for(i=0;i<8192;i++)buf[i]=(int16_t)((i*37)%20000-10000);yp3_dsp_init(&d);yp3_dsp_set_mode(&d,(Yp3SoundMode)m,70);d.crossfade=0;t=now_ms();for(i=0;i<200;i++)yp3_dsp_process(&d,buf,4096,2);printf("%s %.3f us/frame state=%u bytes\n",yp3_sound_mode_name((Yp3SoundMode)m),(now_ms()-t)*1000.0/(200*4096),(unsigned)sizeof(d));}return 0;}

static void print_help(void)
{
    printf(
        "YP3 FFVII Player Simulator (crisp text)\n"
        "Usage: yp3ff7-sim [options]\n"
        "  --music DIR|FILE     scan music files (default assets/demo)\n"
        "  --sprite FILE.ysp    replaceable character sprite sheet\n"
        "  --font-bdf FILE|none BDF font for Japanese titles (default Misaki)\n"
        "  --config FILE        settings file (default yp3ff7.cfg in GUI)\n"
        "  --screen NAME        menu|now|music|playlist|favorites|eq|config|idle\n"
        "  --headless           run without a window\n"
        "  --keys KEYS          U D L R C H; lowercase means long-press\n"
        "  --tick-ms N          simulate N ms in headless mode\n"
        "  --screenshot FILE    write BMP screenshot (headless)\n"
        "  --scale N            display/screenshot scale, 1..6 (default 3)\n"
        "  --battery N          simulated battery percent\n"
        "  --volume N           initial volume percent\n"
        "  --position-ms N      initial playback position\n"
        "  --playing            start playing\n"
        "  --debug              show debug overlay\n"
        "  --scan               print scanned tracks and exit\n"
        "  --memory-report      print memory usage and exit\n"
        "  --dsp-benchmark      benchmark SOUND MODE DSP\n"
        "  --render-effect IN OUT MODE INTENSITY\n"
        "  --log FILE           also write debug log to FILE\n"
        "\nGUI keys: arrows + Enter/Space, hold for long-press/repeat,\n"
        "Up+Left or H/Esc = Home, F1 debug, F2 screenshot, [ ] battery, Q quit.\n");
}

int main(int argc, char **argv)
{
    Options opt;
    Yp3App *app;
    int i, result;
    memset(&opt, 0, sizeof(opt));
    opt.sprite = "assets/sprites/noctis.ysp";
    opt.font_bdf = "assets/fonts/misaki_gothic.bdf";
    opt.screen = "menu";
    opt.scale = 3;
    opt.battery = -1;
    opt.volume = -1;
    opt.sound_intensity = 70;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            print_help();
            return 0;
        } else if (strcmp(arg, "--music") == 0 && i + 1 < argc) opt.music = argv[++i];
        else if (strcmp(arg, "--sprite") == 0 && i + 1 < argc) opt.sprite = argv[++i];
        else if (strcmp(arg, "--font-bdf") == 0 && i + 1 < argc) opt.font_bdf = argv[++i];
        else if (strcmp(arg, "--config") == 0 && i + 1 < argc) {
            opt.config = argv[++i];
            opt.config_explicit = true;
        } else if (strcmp(arg, "--screenshot") == 0 && i + 1 < argc) opt.screenshot = argv[++i];
        else if (strcmp(arg, "--screen") == 0 && i + 1 < argc) opt.screen = argv[++i];
        else if (strcmp(arg, "--keys") == 0 && i + 1 < argc) opt.keys = argv[++i];
        else if (strcmp(arg, "--log") == 0 && i + 1 < argc) opt.log_path = argv[++i];
        else if (strcmp(arg, "--headless") == 0) opt.headless = true;
        else if (strcmp(arg, "--scan") == 0) opt.scan_only = true;
        else if (strcmp(arg, "--memory-report") == 0) opt.memory_report = true;
        else if (strcmp(arg, "--dsp-benchmark") == 0) opt.dsp_benchmark = true;
        else if (strcmp(arg, "--render-effect") == 0 && i + 4 < argc) {
            opt.render_in = argv[++i]; opt.render_out = argv[++i];
            opt.sound_mode = sound_mode_from_name(argv[++i]);
            opt.sound_intensity = atoi(argv[++i]);
        }
        else if (strcmp(arg, "--debug") == 0) opt.debug = true;
        else if (strcmp(arg, "--playing") == 0) opt.playing = true;
        else if (strcmp(arg, "--scale") == 0 && i + 1 < argc) opt.scale = atoi(argv[++i]);
        else if (strcmp(arg, "--battery") == 0 && i + 1 < argc) opt.battery = atoi(argv[++i]);
        else if (strcmp(arg, "--volume") == 0 && i + 1 < argc) opt.volume = atoi(argv[++i]);
        else if (strcmp(arg, "--position-ms") == 0 && i + 1 < argc) opt.position_ms = atoi(argv[++i]);
        else if (strcmp(arg, "--tick-ms") == 0 && i + 1 < argc) opt.tick_ms = atoi(argv[++i]);
        else {
            fprintf(stderr, "unknown or incomplete option: %s\n", arg);
            print_help();
            return 2;
        }
    }
    if (opt.scale < 1) opt.scale = 1;
    if (opt.scale > 6) opt.scale = 6;
    if (opt.dsp_benchmark) return dsp_benchmark();
    if (opt.render_in) return render_effect_wav(&opt);
    if (!opt.headless && !opt.scan_only && !opt.memory_report && !opt.config)
        opt.config = "yp3ff7.cfg";
    if (opt.log_path)
        log_file = fopen(opt.log_path, "w");

    app = (Yp3App *)calloc(1, sizeof(Yp3App));
    if (!app) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    setup_app(app, &opt);

    if (opt.memory_report) {
        print_memory_report(app);
        result = 0;
    } else if (opt.scan_only) {
        for (i = 0; i < app->player.track_count; i++) {
            const Yp3Track *track = &app->player.tracks[i];
            printf("%02d  %s | %s | %s | %d ms | %s\n", i + 1,
                   track->title, track->artist, track->album,
                   track->duration_ms, track->path);
        }
        result = 0;
    } else if (opt.headless) {
        result = run_headless(app, &opt);
    } else {
#ifdef _WIN32
        result = run_gui_win32(app, &opt);
#else
        result = run_gui_x11(app, &opt);
#endif
    }

    if (opt.config && (!opt.headless || opt.config_explicit) && !opt.scan_only && !opt.memory_report)
        yp3_app_save_config(app, opt.config);
    yp3_app_free(app);
    yp3_font_clear_bdf();
    free(app);
    if (log_file)
        fclose(log_file);
    return result;
}
