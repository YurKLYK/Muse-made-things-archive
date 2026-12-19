#ifndef MATERIA_DEVICE_H
#define MATERIA_DEVICE_H
#include "../include/yp3ff7.h"

void materia_process_audio(int16_t *pcm, int frames);
void materia_run(void) __attribute__((noreturn));
void materia_lcd_lock(void);
void materia_lcd_unlock(void);
void materia_usb_wait(intptr_t seqnum);
bool materia_catalog_open(Yp3Player *player);
void materia_catalog_close(void);
void materia_embedded_sprite(Yp3SpriteSheet *sheet);
#endif
