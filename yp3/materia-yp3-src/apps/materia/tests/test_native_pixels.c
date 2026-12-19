/* Compare RGB565 results for the same UI inputs using both LCD storage layouts. */
#include "yp3ff7.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#ifdef MATERIA_NATIVE_LCD
void materia_embedded_sprite(Yp3SpriteSheet *sheet);
static uint16_t lcd[YP3_LCD_WIDTH * YP3_LCD_HEIGHT];
#endif

static Yp3App app;

static void print_frame(Yp3Screen screen, int style, int tick)
{
    yp3_app_set_screen(&app, screen);
    app.font_style = style;
    app.player.playing = true;
    app.player.position_ms = 20590;
    for (int frame = 0; frame < tick; ++frame)
        yp3_app_tick(&app, 30);
    yp3_app_render(&app);
    uint32_t hash = 2166136261u;
    for (int y = 0; y < YP3_LCD_HEIGHT; ++y) {
        for (int x = 0; x < YP3_LCD_WIDTH; ++x) {
            uint16_t color = yp3_fb_get_pixel(&app.fb, x, y);
#ifdef MATERIA_NATIVE_LCD
            uint16_t raw = lcd[y * YP3_LCD_WIDTH + x];
            assert(raw == (uint16_t)((color << 8) | (color >> 8)));
#endif
            hash = (hash ^ color) * 16777619u;
        }
    }
    printf("%d %d %d %08x\n", screen, style, tick, (unsigned)hash);
}

int main(void)
{
    yp3_app_init(&app);
#ifdef MATERIA_NATIVE_LCD
    app.fb.px = lcd;
    materia_embedded_sprite(&app.sprite);
#else
    assert(yp3_font_load_bdf("assets/fonts/misaki_gothic.bdf") == 0);
    assert(yp3_sprite_load(&app.sprite, "assets/sprites/noctis.ysp") == 0);
#endif
    app.sprite_loaded = true;
    app.player.track_count = 1;
    app.player.current = 0;
    app.player.tracks[0].duration_ms = 183000;
    app.player.tracks[0].favorite = true;
    strcpy(app.player.tracks[0].title, "夜空の音楽 - Noctis");
    strcpy(app.player.tracks[0].artist, "星屑 / あの夏");
    strcpy(app.player.tracks[0].album, "旅の記憶 ♪");
    for (int screen = YP3_SCREEN_MENU; screen <= YP3_SCREEN_IDLE; ++screen)
        for (int style = 0; style < 3; ++style)
            print_frame(screen, style, screen == YP3_SCREEN_NOW_PLAYING ? 45 + style : 0);
}
