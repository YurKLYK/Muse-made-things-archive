#include "../include/yp3_input.h"

void yp3_input_press(Yp3App *app, InputState *input, Yp3Button button, long long now)
{
    if (button == YP3_BUTTON_UP) input->up_held = true;
    if (button == YP3_BUTTON_LEFT) input->left_held = true;
    if (button == YP3_BUTTON_RIGHT) input->right_held = true;
    /* Chords fire on the second press and suppress both individual
     * actions (held is cleared, so neither release fires).  Individual
     * actions only fire on release or after the 400 ms hold-repeat,
     * so a chord pressed within that window is clean. */
    if (input->up_held && input->left_held && !input->chord_sent) {
        input->chord_sent = true;
        input->held = YP3_BUTTON_NONE;
        yp3_app_button(app, YP3_BUTTON_HOME, false);
        return;
    }
    if (input->up_held && input->right_held && !input->chord_sent) {
        input->chord_sent = true;
        input->held = YP3_BUTTON_NONE;
        yp3_app_button(app, YP3_BUTTON_REPEAT, false);
        return;
    }
    if (input->held != YP3_BUTTON_NONE)
        return;
    input->held = button;
    input->pressed_ms = now;
    input->last_repeat_ms = input->pressed_ms;
    input->long_sent = false;
    input->repeated = false;
}

void yp3_input_release(Yp3App *app, InputState *input, Yp3Button button, long long now)
{
    long long duration;
    if (button == YP3_BUTTON_UP) input->up_held = false;
    if (button == YP3_BUTTON_LEFT) input->left_held = false;
    if (button == YP3_BUTTON_RIGHT) input->right_held = false;
    if (!input->up_held && !input->left_held && !input->right_held)
        input->chord_sent = false;
    if (input->held != button)
        return;
    duration = now - input->pressed_ms;
    if (!input->long_sent && !input->repeated)
        yp3_app_button(app, button, duration >= 550);
    input->held = YP3_BUTTON_NONE;
}

void yp3_input_tick(Yp3App *app, InputState *input, long long now)
{
    if (input->held == YP3_BUTTON_NONE)
        return;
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

