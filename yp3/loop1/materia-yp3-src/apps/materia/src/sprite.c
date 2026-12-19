#include "../include/yp3ff7.h"
#ifdef MATERIA_PERF
#include "../device/perf.h"
#endif

#include <string.h>
#ifndef MATERIA_DEVICE
#include <stdio.h>
#include <stdlib.h>

/* .ysp format, all integers little-endian:
 *   char magic[4] = "YSP1"
 *   u16 frame_w, frame_h, frames_x, frames_y
 *   u8 palette_count, transparent_index, reserved[2]
 *   u16 palette[palette_count]  (RGB565)
 *   u8 pixels[frame_w*frames_x * frame_h*frames_y] (palette indexes)
 *
 * The simulator loads the whole sheet.  A device port should keep only
 * the palette plus one decoded frame in RAM and stream the next frame
 * from microSD, or store frames pre-split on the card.
 */
static uint16_t get_u16le(const unsigned char *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

int yp3_sprite_load(Yp3SpriteSheet *sheet, const char *path)
{
    FILE *f;
    unsigned char header[16];
    size_t pixel_bytes;
    memset(sheet, 0, sizeof(*sheet));
    f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fread(header, 1, sizeof(header), f) != sizeof(header) ||
        memcmp(header, "YSP1", 4) != 0) {
        fclose(f);
        return -1;
    }
    sheet->frame_w = get_u16le(header + 4);
    sheet->frame_h = get_u16le(header + 6);
    sheet->frames_x = get_u16le(header + 8);
    sheet->frames_y = get_u16le(header + 10);
    sheet->palette_count = header[12];
    sheet->transparent_index = header[13];
    if (sheet->frame_w < 1 || sheet->frame_w > 128 ||
        sheet->frame_h < 1 || sheet->frame_h > 160 ||
        sheet->frames_x < 1 || sheet->frames_x > 16 ||
        sheet->frames_y < 1 || sheet->frames_y > 16 ||
        sheet->palette_count < 1 || sheet->palette_count > 64) {
        fclose(f);
        memset(sheet, 0, sizeof(*sheet));
        return -1;
    }
    {
        int i;
        for (i = 0; i < sheet->palette_count; i++) {
            unsigned char bytes[2];
            if (fread(bytes, 1, 2, f) != 2) {
                fclose(f);
                memset(sheet, 0, sizeof(*sheet));
                return -1;
            }
            sheet->palette[i] = get_u16le(bytes);
        }
    }
    pixel_bytes = (size_t)sheet->frame_w * (size_t)sheet->frames_x *
                  (size_t)sheet->frame_h * (size_t)sheet->frames_y;
    sheet->pixels = (uint8_t *)malloc(pixel_bytes);
    if (!sheet->pixels) {
        fclose(f);
        memset(sheet, 0, sizeof(*sheet));
        return -1;
    }
    if (fread(sheet->pixels, 1, pixel_bytes, f) != pixel_bytes) {
        fclose(f);
        yp3_sprite_free(sheet);
        return -1;
    }
    fclose(f);
    sheet->pixel_bytes = pixel_bytes;
    return 0;
}

void yp3_sprite_free(Yp3SpriteSheet *sheet)
{
    if (!sheet)
        return;
    free(sheet->pixels);
    memset(sheet, 0, sizeof(*sheet));
}

#endif /* host sprite file loader */

YP3_HOT void yp3_sprite_draw(Yp3Framebuffer *fb, const Yp3SpriteSheet *sheet,
                     int frame_x, int frame_y, int x, int y,
                     int draw_w, int draw_h)
{
    int sheet_w, src_x0, src_y0, dx, dy;
    if (!sheet)
        return;
    if (draw_w <= 0) draw_w = sheet->frame_w;
    if (draw_h <= 0) draw_h = sheet->frame_h;
    frame_x %= sheet->frames_x;
    frame_y %= sheet->frames_y;
    if (frame_x < 0) frame_x += sheet->frames_x;
    if (frame_y < 0) frame_y += sheet->frames_y;
#ifdef MATERIA_DEVICE
    /* The YP3 always shows this character at native size. Generated opaque
       RGB565 spans live in flash; no palette lookup or transparency loop. */
    if (sheet->row_offsets && sheet->span_words &&
        draw_w == sheet->frame_w && draw_h == sheet->frame_h) {
        Yp3Rect clip = fb->clip.w ? fb->clip :
            (Yp3Rect){0, 0, YP3_LCD_WIDTH, YP3_LCD_HEIGHT};
        int left = x > clip.x ? x : clip.x;
        int right = x + draw_w < clip.x + clip.w ? x + draw_w : clip.x + clip.w;
        int top = y > clip.y ? y : clip.y;
        int bottom = y + draw_h < clip.y + clip.h ? y + draw_h : clip.y + clip.h;
        if (left < 0) left = 0;
        if (right > YP3_LCD_WIDTH) right = YP3_LCD_WIDTH;
        if (top < 0) top = 0;
        if (bottom > YP3_LCD_HEIGHT) bottom = YP3_LCD_HEIGHT;
#ifdef MATERIA_PERF
        uint32_t perf_start = materia_perf_start();
#endif
        int frame = frame_y * sheet->frames_x + frame_x;
        for (int screen_y = top; screen_y < bottom; ++screen_y) {
            int row = frame * sheet->frame_h + screen_y - y;
            int at = sheet->row_offsets[row];
            int end = sheet->row_offsets[row + 1];
            while (at < end) {
                unsigned header = sheet->span_words[at++];
                int start = x + (header >> 8);
                int length = header & 255;
                int from = start > left ? start : left;
                int to = start + length < right ? start + length : right;
                if (from < to) {
                    memcpy(fb->px + screen_y * YP3_LCD_WIDTH + from,
                           sheet->span_words + at + from - start,
                           (size_t)(to - from) * sizeof(uint16_t));
                    fb->pixels_written += to - from;
                }
                at += length;
            }
        }
        ++fb->draw_calls;
#ifdef MATERIA_PERF
        materia_perf_end(MATERIA_SPRITE, perf_start);
#endif
        return;
    }
#endif
    if (!sheet->pixels)
        return;
    sheet_w = sheet->frame_w * sheet->frames_x;
    src_x0 = frame_x * sheet->frame_w;
    src_y0 = frame_y * sheet->frame_h;
    int first = 0, last = draw_h;
    if (fb->clip.w) {
        if (fb->clip.y > y)
            first = fb->clip.y - y;
        if (fb->clip.y + fb->clip.h < y + draw_h)
            last = fb->clip.y + fb->clip.h - y;
    }
    bool unscaled = draw_w == sheet->frame_w && draw_h == sheet->frame_h;
    for (dy = first; dy < last; dy++) {
        int sy = src_y0 + (unscaled ? dy : dy * sheet->frame_h / draw_h);
        for (dx = 0; dx < draw_w; dx++) {
            int sx = src_x0 + (unscaled ? dx : dx * sheet->frame_w / draw_w);
            uint8_t index = sheet->pixels[sy * sheet_w + sx];
            if (index == sheet->transparent_index || index >= sheet->palette_count)
                continue;
            yp3_fb_pixel(fb, x + dx, y + dy, sheet->palette[index]);
        }
    }
}
