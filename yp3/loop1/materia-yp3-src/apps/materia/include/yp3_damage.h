#ifndef YP3_DAMAGE_H
#define YP3_DAMAGE_H
#include "yp3ff7.h"

/* Each row retains the smallest x interval requiring composition. */
typedef struct {
    uint8_t left[YP3_LCD_HEIGHT];
    uint8_t right[YP3_LCD_HEIGHT];
} Yp3Damage;

typedef struct {
    bool valid, playing, shuffle, icons_mono, status_visible;
    Yp3Screen screen;
    int track, count, menu, list_scroll, list_index, battery, volume;
    int repeat, sound, font, jacket, seconds, progress, cursor_y, bob;
    int marquee[7];
    int status_until;
    Yp3Rect character;
    int char_frame, char_direction;
} Yp3View;

void yp3_damage_add(Yp3Damage *damage, Yp3Rect rect);
bool yp3_damage_take(Yp3Damage *damage, Yp3Rect *rect, int max_rows);
void yp3_app_damage(Yp3App *app, Yp3View *previous, Yp3Damage *damage,
                    bool input_changed, bool animate, bool update_progress);
void yp3_app_tick_animation(Yp3App *app, int elapsed_ms, bool animate);
#endif
