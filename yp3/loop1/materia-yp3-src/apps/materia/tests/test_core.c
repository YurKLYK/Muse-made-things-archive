#include "yp3ff7.h"
#include "yp3_input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                 \
        }                                                               \
    } while (0)

static void test_framebuffer(void)
{
    Yp3Framebuffer fb;
    CHECK(YP3_FRAMEBUFFER_BYTES == 40960);
    yp3_fb_init(&fb);
    yp3_fb_begin_frame(&fb);
    yp3_fb_rect(&fb, 10, 20, 30, 40, yp3_rgb565(255, 0, 0));
    CHECK(yp3_fb_get_pixel(&fb, 10, 20) == yp3_rgb565(255, 0, 0));
    CHECK(fb.dirty.x == 10 && fb.dirty.y == 20);
    CHECK(fb.dirty.w == 30 && fb.dirty.h == 40);
    CHECK(fb.pixels_written == 1200);
    CHECK(yp3_fb_write_bmp(&fb, "build/test-framebuffer.bmp", 2) == 0);
}

static void test_text_and_bdf(void)
{
    const char *p = "Aほ";
    FILE *f;
    CHECK(yp3_utf8_next(&p) == 'A');
    CHECK(yp3_utf8_next(&p) == 0x307b);
    CHECK(yp3_text_width("ABC") == 18);
    CHECK(yp3_text_width("ほしくず") == 32);

    f = fopen("build/test-font.bdf", "w");
    CHECK(f != NULL);
    if (f) {
        fputs("STARTFONT 2.1\nFONT test\nSIZE 8 75 75\n"
              "FONTBOUNDINGBOX 8 8 0 0\nSTARTCHAR U+9B5A\n"
              "ENCODING 39770\nSWIDTH 1000 0\nDWIDTH 8 0\n"
              "BBX 8 8 0 0\nBITMAP\nFF\n81\n81\nFF\n81\n81\n81\nFF\n"
              "ENDCHAR\nENDFONT\n", f);
        fclose(f);
        CHECK(yp3_font_load_bdf("build/test-font.bdf") == 0);
        CHECK(yp3_font_bdf_glyph_count() == 1);
        yp3_font_clear_bdf();
    }
}

static void test_player(void)
{
    Yp3Player player;
    yp3_player_init(&player);
    CHECK(yp3_player_add_demo_tracks(&player) == 5);
    CHECK(player.track_count == 5);
    CHECK(strcmp(player.tracks[0].title, "ほしくずのうた") == 0);
    CHECK(player.tracks[0].duration_ms > 0);
    yp3_player_play_index(&player, 0);
    yp3_player_tick(&player, 1000);
    CHECK(player.position_ms == 1000);
    yp3_player_seek(&player, -5000);
    CHECK(player.position_ms == 0);
    yp3_player_seek(&player, 999999);
    CHECK(player.position_ms == player.tracks[0].duration_ms);
    yp3_player_set_volume(&player, 140);
    CHECK(player.volume == 100);
    yp3_player_set_volume(&player, -5);
    CHECK(player.volume == 0);
    yp3_player_next(&player, false);
    CHECK(player.current == 1);
    yp3_player_previous(&player);
    CHECK(player.current == 0);
    CHECK(yp3_player_playlist_permille(&player) >= 0);
    CHECK(yp3_parse_wav_duration_ms("assets/demo/01_hoshikuzu.wav") > 10000);
}

static void test_sprite(void)
{
    Yp3SpriteSheet sheet;
    Yp3Framebuffer fb;
    CHECK(yp3_sprite_load(&sheet, "assets/sprites/cloud_placeholder.ysp") == 0);
    CHECK(sheet.frame_w == 32 && sheet.frame_h == 32);
    CHECK(sheet.frames_x == 4 && sheet.frames_y == 4);
    yp3_fb_init(&fb);
    yp3_fb_begin_frame(&fb);
    yp3_fb_rect(&fb, 0, 0, 32, 32, yp3_rgb565(0, 0, 128));
    yp3_sprite_draw(&fb, &sheet, 0, 0, 0, 0, 32, 32);
    CHECK(fb.pixels_written > 1024);
    yp3_sprite_free(&sheet);
}

static void test_app_flow(void)
{
    Yp3App *app = (Yp3App *)calloc(1, sizeof(Yp3App));
    CHECK(app != NULL);
    if (!app)
        return;
    yp3_app_init(app);
    yp3_player_add_demo_tracks(&app->player);
    CHECK(yp3_sprite_load(&app->sprite,
                          "assets/sprites/cloud_placeholder.ysp") == 0);
    app->sprite_loaded = true;

    yp3_app_button(app, YP3_BUTTON_DOWN, false);
    CHECK(app->menu_index == 1);
    yp3_app_button(app, YP3_BUTTON_CENTER, false);
    CHECK(app->screen == YP3_SCREEN_MUSIC);
    yp3_app_button(app, YP3_BUTTON_DOWN, false);
    yp3_app_button(app, YP3_BUTTON_CENTER, false);
    CHECK(app->screen == YP3_SCREEN_NOW_PLAYING);
    CHECK(app->player.current == 1);
    CHECK(app->player.playing);
    yp3_app_button(app, YP3_BUTTON_CENTER, false);
    CHECK(!app->player.playing);
    yp3_app_button(app, YP3_BUTTON_UP, false);
    CHECK(app->player.volume == 77);
    yp3_app_button(app, YP3_BUTTON_CENTER, true);
    CHECK(app->player.tracks[1].favorite);
    yp3_app_button(app, YP3_BUTTON_HOME, false);
    CHECK(app->screen == YP3_SCREEN_MENU);

    /* Up+Right chord cycles OFF -> ONE -> ALL -> BGMORE -> OFF. */
    app->player.repeat = YP3_REPEAT_OFF;
    yp3_app_button(app, YP3_BUTTON_REPEAT, false);
    CHECK(app->player.repeat == YP3_REPEAT_ONE);
    CHECK(strcmp(app->status, "REPEAT ONE") == 0);
    yp3_app_button(app, YP3_BUTTON_REPEAT, false);
    CHECK(app->player.repeat == YP3_REPEAT_ALL);
    yp3_app_button(app, YP3_BUTTON_REPEAT, false);
    CHECK(app->player.repeat == YP3_REPEAT_BGMORE);
    yp3_app_button(app, YP3_BUTTON_REPEAT, false);
    CHECK(app->player.repeat == YP3_REPEAT_OFF);

    /* Chord input: Up then Right fires REPEAT once and suppresses the
     * individual volume-up / next-track actions on release. */
    {
        InputState input;
        int volume_before, current_before;
        memset(&input, 0, sizeof(input));
        app->player.repeat = YP3_REPEAT_OFF;
        volume_before = app->player.volume;
        current_before = app->player.current;
        yp3_input_press(app, &input, YP3_BUTTON_UP, 1000);
        yp3_input_press(app, &input, YP3_BUTTON_RIGHT, 1100);
        CHECK(app->player.repeat == YP3_REPEAT_ONE);
        yp3_input_release(app, &input, YP3_BUTTON_RIGHT, 1200);
        yp3_input_release(app, &input, YP3_BUTTON_UP, 1250);
        CHECK(app->player.volume == volume_before);
        CHECK(app->player.current == current_before);
        /* Right then Up order also works, and re-arms after release. */
        yp3_input_press(app, &input, YP3_BUTTON_RIGHT, 2000);
        yp3_input_press(app, &input, YP3_BUTTON_UP, 2050);
        CHECK(app->player.repeat == YP3_REPEAT_ALL);
        yp3_input_release(app, &input, YP3_BUTTON_UP, 2100);
        yp3_input_release(app, &input, YP3_BUTTON_RIGHT, 2150);
        /* A plain Up press/release still does its individual action. */
        yp3_app_set_screen(app, YP3_SCREEN_NOW_PLAYING);
        yp3_input_press(app, &input, YP3_BUTTON_UP, 3000);
        yp3_input_release(app, &input, YP3_BUTTON_UP, 3100);
        CHECK(app->player.volume == volume_before + 5);
        app->player.volume = volume_before;
        app->player.repeat = YP3_REPEAT_ALL;
        yp3_app_set_screen(app, YP3_SCREEN_MENU);
    }

    app->idle_timeout_ms = 1000;
    yp3_app_tick(app, 250);
    yp3_app_tick(app, 250);
    yp3_app_tick(app, 250);
    yp3_app_tick(app, 250);
    CHECK(app->screen == YP3_SCREEN_IDLE);
    yp3_app_button(app, YP3_BUTTON_DOWN, false);
    CHECK(app->screen == YP3_SCREEN_MENU);

    yp3_app_render(app);
    CHECK(app->fb.pixels_written > YP3_LCD_WIDTH * YP3_LCD_HEIGHT);
    CHECK(yp3_app_save_config(app, "build/test-config.cfg") == 0);
    app->player.volume = 10;
    CHECK(yp3_app_load_config(app, "build/test-config.cfg") == 0);
    CHECK(app->player.volume == 77);
    CHECK(app->player.tracks[1].favorite);
    yp3_app_free(app);
    free(app);
}

static const unsigned char test_png[] = {
    137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,4,0,0,0,2,
    8,2,0,0,0,240,202,234,52,0,0,0,16,73,68,65,84,120,156,99,252,
    207,128,0,76,72,108,6,0,25,53,1,3,27,47,75,18,0,0,0,0,73,69,
    78,68,174,66,96,130
};

static const unsigned char test_jpeg[] = {
    255,216,255,224,0,16,74,70,73,70,0,1,1,0,0,1,0,1,0,0,255,219,0,67,
    0,8,6,6,7,6,5,8,7,7,7,9,9,8,10,12,20,13,12,11,11,12,25,18,19,15,
    20,29,26,31,30,29,26,28,28,32,36,46,39,32,34,44,35,28,28,40,55,41,
    44,48,49,52,52,52,31,39,57,61,56,50,60,46,51,52,50,255,219,0,67,1,9,
    9,9,12,11,12,24,13,13,24,50,33,28,33,50,50,50,50,50,50,50,50,50,50,
    50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,
    50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,255,192,0,17,8,0,8,0,8,
    3,1,34,0,2,17,1,3,17,1,255,196,0,31,0,0,1,5,1,1,1,1,1,1,0,0,0,0,0,
    0,0,0,1,2,3,4,5,6,7,8,9,10,11,255,196,0,181,16,0,2,1,3,3,2,4,3,5,5,
    4,4,0,0,1,125,1,2,3,0,4,17,5,18,33,49,65,6,19,81,97,7,34,113,20,50,
    129,145,161,8,35,66,177,193,21,82,209,240,36,51,98,114,130,9,10,22,
    23,24,25,26,37,38,39,40,41,42,52,53,54,55,56,57,58,67,68,69,70,71,72,
    73,74,83,84,85,86,87,88,89,90,99,100,101,102,103,104,105,106,115,116,
    117,118,119,120,121,122,130,131,132,133,134,135,136,137,138,146,147,
    148,149,150,151,152,153,154,162,163,164,165,166,167,168,169,170,178,
    179,180,181,182,183,184,185,186,194,195,196,197,198,199,200,201,202,
    210,211,212,213,214,215,216,217,218,225,226,227,228,229,230,231,232,
    233,234,241,242,243,244,245,246,247,248,249,250,255,196,0,31,1,0,3,1,
    1,1,1,1,1,1,1,1,0,0,0,0,0,0,1,2,3,4,5,6,7,8,9,10,11,255,196,0,181,
    17,0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,119,0,1,2,3,17,4,5,33,49,6,18,65,
    81,7,97,113,19,34,50,129,8,20,66,145,161,177,193,9,35,51,82,240,21,
    98,114,209,10,22,36,52,225,37,241,23,24,25,26,38,39,40,41,42,53,54,
    55,56,57,58,67,68,69,70,71,72,73,74,83,84,85,86,87,88,89,90,99,100,
    101,102,103,104,105,106,115,116,117,118,119,120,121,122,130,131,132,
    133,134,135,136,137,138,146,147,148,149,150,151,152,153,154,162,163,
    164,165,166,167,168,169,170,178,179,180,181,182,183,184,185,186,194,
    195,196,197,198,199,200,201,202,210,211,212,213,214,215,216,217,218,
    226,227,228,229,230,231,232,233,234,242,243,244,245,246,247,248,249,
    250,255,218,0,12,3,1,0,2,17,3,17,0,63,0,199,162,138,43,244,195,243,
    211,255,217
};

static void write_u32be(FILE *f, unsigned value)
{
    fputc((int)(value >> 24) & 255, f);
    fputc((int)(value >> 16) & 255, f);
    fputc((int)(value >> 8) & 255, f);
    fputc((int)value & 255, f);
}

static void write_synchsafe(FILE *f, unsigned value)
{
    fputc((int)(value >> 21) & 127, f);
    fputc((int)(value >> 14) & 127, f);
    fputc((int)(value >> 7) & 127, f);
    fputc((int)value & 127, f);
}

static int write_mp3_with_art(const char *path, int version,
                              const unsigned char *image, size_t image_size,
                              bool corrupt_frame_size)
{
    FILE *f = fopen(path, "wb");
    unsigned payload_size;
    unsigned frame_header_size;
    if (!f)
        return -1;
    if (version == 2) {
        payload_size = 1 + 3 + 1 + 1 + (unsigned)image_size;
        frame_header_size = 6;
    } else {
        payload_size = 1 + (image == test_png ? 10u : 11u) + 1 + 1 +
                       (unsigned)image_size;
        frame_header_size = 10;
    }
    fputs("ID3", f);
    fputc(version, f);
    fputc(0, f);
    fputc(0, f);
    write_synchsafe(f, frame_header_size + payload_size);
    if (version == 2) {
        fputs("PIC", f);
        fputc((int)(payload_size >> 16) & 255, f);
        fputc((int)(payload_size >> 8) & 255, f);
        fputc((int)payload_size & 255, f);
        fputc(0, f);
        fputs(image == test_png ? "PNG" : "JPG", f);
        fputc(3, f);
        fputc(0, f);
    } else {
        fputs("APIC", f);
        write_u32be(f, corrupt_frame_size ? 0x7fffffffu : payload_size);
        fputc(0, f);
        fputc(0, f);
        fputc(0, f);
        fputs(image == test_png ? "image/png" : "image/jpeg", f);
        fputc(0, f);
        fputc(3, f);
        fputc(0, f);
    }
    fwrite(image, 1, image_size, f);
    fputs("not-real-mpeg-audio", f);
    return fclose(f);
}

static void test_album_art(void)
{
    unsigned char *encoded = NULL;
    size_t encoded_size = 0;
    char mime[64];
    Yp3AlbumArt art;
    Yp3App *app;
    Yp3MemoryStats stats;

    CHECK(write_mp3_with_art("build/test-art-png.mp3", 3,
                             test_png, sizeof(test_png), false) == 0);
    CHECK(write_mp3_with_art("build/test-art-jpeg.mp3", 2,
                             test_jpeg, sizeof(test_jpeg), false) == 0);
    CHECK(write_mp3_with_art("build/test-art-corrupt.mp3", 3,
                             test_png, sizeof(test_png), true) == 0);

    CHECK(yp3_album_art_extract("build/test-art-png.mp3", &encoded,
                                &encoded_size, mime, sizeof(mime)) == 0);
    CHECK(encoded_size == sizeof(test_png));
    CHECK(strcmp(mime, "image/png") == 0);
    CHECK(encoded && memcmp(encoded, test_png, sizeof(test_png)) == 0);
    free(encoded);
    encoded = NULL;

    CHECK(yp3_album_art_extract("build/test-art-jpeg.mp3", &encoded,
                                &encoded_size, mime, sizeof(mime)) == 0);
    CHECK(encoded_size == sizeof(test_jpeg));
    CHECK(strcmp(mime, "image/jpeg") == 0);
    free(encoded);

    CHECK(yp3_album_art_extract("build/test-art-corrupt.mp3", &encoded,
                                &encoded_size, mime, sizeof(mime)) != 0);
    CHECK(yp3_album_art_extract("assets/demo/01_hoshikuzu.wav", &encoded,
                                &encoded_size, mime, sizeof(mime)) != 0);

#if defined(_WIN32) || defined(YP3_HAVE_LIBPNG)
    CHECK(yp3_album_art_load_for_track(&art, "build/test-art-png.mp3") == 0);
    CHECK(art.loaded && art.width == 48 && art.height == 24);
    CHECK(art.pixels[0] == yp3_rgb565(255, 0, 0));
#endif
#if defined(_WIN32) || defined(YP3_HAVE_LIBJPEG)
    CHECK(yp3_album_art_load_for_track(&art, "build/test-art-jpeg.mp3") == 0);
    CHECK(art.loaded && art.width == 48 && art.height == 48);
#endif
    CHECK(yp3_album_art_load_for_track(&art,
                                       "build/test-art-corrupt.mp3") != 0);
    CHECK(!art.loaded);

    app = (Yp3App *)calloc(1, sizeof(Yp3App));
    CHECK(app != NULL);
    if (!app)
        return;
    yp3_app_init(app);
    app->player.track_count = 2;
    app->player.current = 0;
    strcpy(app->player.tracks[0].path, "build/test-art-png.mp3");
    strcpy(app->player.tracks[0].title, "PNG ART");
    app->player.tracks[0].duration_ms = 10000;
    strcpy(app->player.tracks[1].path, "assets/demo/01_hoshikuzu.wav");
    strcpy(app->player.tracks[1].title, "NO ART");
    app->player.tracks[1].duration_ms = 10000;
    app->player.position_ms = 5000;
    yp3_app_set_screen(app, YP3_SCREEN_NOW_PLAYING);
    yp3_app_render(app);
    CHECK(strcmp(app->album_art.source_path,
                 "build/test-art-png.mp3") == 0);
    yp3_player_next(&app->player, false);
    yp3_app_render(app);
    CHECK(strcmp(app->album_art.source_path,
                 "assets/demo/01_hoshikuzu.wav") == 0);
    CHECK(!app->album_art.loaded);
    yp3_app_memory_stats(app, &stats);
    CHECK(stats.framebuffer_bytes == 40960);
    CHECK(stats.album_art_buffer_bytes == 4608);
    CHECK(stats.core_state_bytes > 0);
    CHECK(stats.builtin_font_bytes > 0);
    yp3_app_free(app);
    free(app);
}

static void test_character_walks_while_playing(void)
{
    Yp3App *app = (Yp3App *)calloc(1, sizeof(Yp3App));
    int i, start_x, moved = 0, frames_seen = 0;
    CHECK(app != NULL);
    if (!app) return;
    yp3_app_init(app);
    app->player.playing = true;
    app->char_x = app->char_target_x = 72;
    app->char_y = app->char_target_y = 122;
    app->char_pause_ms = 5000;
    start_x = app->char_x;
    for (i = 0; i < 40; i++) {
        yp3_app_tick(app, 120);
        CHECK(app->char_pause_ms == 0);
        if (app->char_x != start_x) moved = 1;
        if (app->char_frame != 0) frames_seen = 1;
    }
    CHECK(moved);
    CHECK(frames_seen);
    /* Constant speed: irregular tick chunks totalling the same time
     * must move the mascot the same distance. */
    app->char_x = 72;
    app->char_target_x = 89;
    app->char_step_ms = 0;
    for (i = 0; i < 10; i++)
        yp3_app_tick(app, 37);
    {
        int irregular_x = app->char_x;
        app->char_x = 72;
        app->char_target_x = 89;
        app->char_step_ms = 0;
        yp3_app_tick(app, 250);
        yp3_app_tick(app, 120);
        CHECK(app->char_x == irregular_x);
    }
    yp3_app_free(app);
    free(app);
}
static void test_bgmore_loop(void)
{
    Yp3Player player;
    yp3_player_init(&player);
    player.track_count = 1;
    player.current = 0;
    player.playing = true;
    player.repeat = YP3_REPEAT_BGMORE;
    player.tracks[0].duration_ms = 60000;
    player.tracks[0].loop_start_ms = 10000;
    player.tracks[0].loop_end_ms = 40000;
    player.position_ms = 39900;
    yp3_player_tick(&player, 250);
    CHECK(player.position_ms == 10150);
}
static void test_dsp(void){Yp3Dsp d;int16_t pcm[]={1000,-1000,20000,-20000};yp3_dsp_init(&d);yp3_dsp_process(&d,pcm,2,2);CHECK(pcm[0]==1000&&pcm[2]==20000);yp3_dsp_set_mode(&d,YP3_SOUND_AM,70);d.crossfade=0;yp3_dsp_process(&d,pcm,2,2);CHECK(pcm[0]==pcm[1]);CHECK(sizeof(d)<1200);}
int main(void)
{
    test_framebuffer();
    test_text_and_bdf();
    test_player();
    test_sprite();
    test_album_art();
    test_app_flow();
    test_character_walks_while_playing();
    test_bgmore_loop();
    test_dsp();
    if (failures) {
        fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    printf("all yp3ff7 core tests passed\n");
    return 0;
}
