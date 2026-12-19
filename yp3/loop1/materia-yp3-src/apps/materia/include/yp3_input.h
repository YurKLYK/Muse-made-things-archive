#ifndef YP3_INPUT_H
#define YP3_INPUT_H
#include "yp3ff7.h"

typedef struct {
    Yp3Button held;
    long long pressed_ms;
    long long last_repeat_ms;
    bool long_sent;
    bool repeated;
    bool up_held;
    bool left_held;
    bool right_held;
    bool chord_sent;
} InputState;

void yp3_input_press(Yp3App *app, InputState *input, Yp3Button button, long long now);
void yp3_input_release(Yp3App *app, InputState *input, Yp3Button button, long long now);
void yp3_input_tick(Yp3App *app, InputState *input, long long now);
#endif
