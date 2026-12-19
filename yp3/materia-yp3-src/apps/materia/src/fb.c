#include "../include/yp3ff7.h"
#ifdef MATERIA_PERF
#include "../device/perf.h"
#endif

#ifndef MATERIA_DEVICE
#include <stdio.h>
#endif

static inline uint16_t lcd_pixel(uint16_t color)
{
#ifdef MATERIA_NATIVE_LCD
    return (uint16_t)((color << 8) | (color >> 8));
#else
    return color;
#endif
}
#include <string.h>

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Clip the output while preserving the original primitive coordinates. */
static Yp3Rect draw_bounds(const Yp3Framebuffer *fb, int x, int y, int w, int h)
{
    Yp3Rect c = fb->clip.w ? fb->clip :
        (Yp3Rect){0, 0, YP3_LCD_WIDTH, YP3_LCD_HEIGHT};
    int right = clampi(x + w, c.x, c.x + c.w);
    int bottom = clampi(y + h, c.y, c.y + c.h);
    int left = clampi(x, c.x, c.x + c.w);
    int top = clampi(y, c.y, c.y + c.h);
    return (Yp3Rect){left, top, right - left, bottom - top};
}

static void dirty_union(Yp3Framebuffer *fb, int x, int y, int w, int h)
{
    int x2, y2, dx2, dy2;
    if (w <= 0 || h <= 0)
        return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > YP3_LCD_WIDTH) w = YP3_LCD_WIDTH - x;
    if (y + h > YP3_LCD_HEIGHT) h = YP3_LCD_HEIGHT - y;
    if (w <= 0 || h <= 0)
        return;
    x2 = x + w;
    y2 = y + h;
    if (fb->dirty.w > 0 && x >= fb->dirty.x && y >= fb->dirty.y &&
        x2 <= fb->dirty.x + fb->dirty.w && y2 <= fb->dirty.y + fb->dirty.h)
        return; /* already covered: common for text/sprite pixels */
    if (fb->dirty.w <= 0 || fb->dirty.h <= 0) {
        fb->dirty.x = x;
        fb->dirty.y = y;
        fb->dirty.w = w;
        fb->dirty.h = h;
        return;
    }
    dx2 = fb->dirty.x + fb->dirty.w;
    dy2 = fb->dirty.y + fb->dirty.h;
    if (x < fb->dirty.x) fb->dirty.x = x;
    if (y < fb->dirty.y) fb->dirty.y = y;
    if (x2 > dx2) dx2 = x2;
    if (y2 > dy2) dy2 = y2;
    fb->dirty.w = dx2 - fb->dirty.x;
    fb->dirty.h = dy2 - fb->dirty.y;
}

void yp3_fb_init(Yp3Framebuffer *fb)
{
    memset(fb, 0, sizeof(*fb));
}

void yp3_fb_begin_frame(Yp3Framebuffer *fb)
{
    fb->dirty.x = fb->dirty.y = fb->dirty.w = fb->dirty.h = 0;
    fb->pixels_written = 0;
    fb->draw_calls = 0;
}

YP3_HOT void yp3_fb_pixel(Yp3Framebuffer *fb, int x, int y, uint16_t color)
{
    if ((unsigned)x >= YP3_LCD_WIDTH || (unsigned)y >= YP3_LCD_HEIGHT ||
        !yp3_fb_intersects(fb, x, y, 1, 1))
        return;
    fb->px[y * YP3_LCD_WIDTH + x] = lcd_pixel(color);
    fb->pixels_written++;
    dirty_union(fb, x, y, 1, 1);
}

uint16_t yp3_fb_get_pixel(const Yp3Framebuffer *fb, int x, int y)
{
    if ((unsigned)x >= YP3_LCD_WIDTH || (unsigned)y >= YP3_LCD_HEIGHT)
        return 0;
    return lcd_pixel(fb->px[y * YP3_LCD_WIDTH + x]);
}

YP3_HOT void yp3_fb_rect(Yp3Framebuffer *fb, int x, int y, int w, int h, uint16_t color)
{
    Yp3Rect bounds = draw_bounds(fb, x, y, w, h);
    fb->draw_calls++;
    if (bounds.w <= 0 || bounds.h <= 0)
        return;
    color = lcd_pixel(color);
    for (int yy = bounds.y; yy < bounds.y + bounds.h; ++yy) {
        uint16_t *row = &fb->px[yy * YP3_LCD_WIDTH + bounds.x];
        for (int xx = 0; xx < bounds.w; ++xx)
            row[xx] = color;
    }
    fb->pixels_written += bounds.w * bounds.h;
    dirty_union(fb, bounds.x, bounds.y, bounds.w, bounds.h);
}

static void unpack565(uint16_t c, int *r, int *g, int *b)
{
    *r = (c >> 11) & 31;
    *g = (c >> 5) & 63;
    *b = c & 31;
}

YP3_HOT void yp3_fb_gradient_rect(Yp3Framebuffer *fb, int x, int y, int w, int h,
                          uint16_t top_left, uint16_t bottom_right)
{
    int r0, g0, b0, r1, g1, b1;
    if (w <= 0 || h <= 0)
        return;
    Yp3Rect bounds = draw_bounds(fb, x, y, w, h);
    if (bounds.w <= 0 || bounds.h <= 0)
        return;
#ifdef MATERIA_PERF
    uint32_t perf_start = materia_perf_start();
#endif
    unpack565(top_left, &r0, &g0, &b0);
    unpack565(bottom_right, &r1, &g1, &b1);
    /* Fixed-point incremental interpolation: no per-pixel division
     * (was 4 divisions/pixel, brutal from uncached XIP flash). */
    int dw = w > 1 ? w - 1 : 1, dh = h > 1 ? h - 1 : 1;
    int u0 = (bounds.x - x) * 256 / dw;
    int ustep = 256 / dw;
    fb->draw_calls++;
    for (int py = bounds.y; py < bounds.y + bounds.h; ++py) {
        int v = (py - y) * 256 / dh;
        int t = (u0 + v) << 7; /* 8.8 fixed point of (u+v)/2 in 0..255 */
        int tstep = ustep << 7;
        uint16_t *row = &fb->px[py * YP3_LCD_WIDTH + bounds.x];
        for (int i = 0; i < bounds.w; ++i) {
            int tt = t >> 8;
            int r = r0 + ((r1 - r0) * tt >> 8);
            int g = g0 + ((g1 - g0) * tt >> 8);
            int b = b0 + ((b1 - b0) * tt >> 8);
            row[i] = lcd_pixel((uint16_t)((r << 11) | (g << 5) | b));
            t += tstep;
        }
    }
    fb->pixels_written += bounds.w * bounds.h;
    dirty_union(fb, bounds.x, bounds.y, bounds.w, bounds.h);
#ifdef MATERIA_PERF
    materia_perf_end(MATERIA_GRADIENT, perf_start);
#endif
}

YP3_HOT void yp3_fb_hline(Yp3Framebuffer *fb, int x, int y, int w, uint16_t color)
{
    yp3_fb_rect(fb, x, y, w, 1, color);
}

YP3_HOT void yp3_fb_vline(Yp3Framebuffer *fb, int x, int y, int h, uint16_t color)
{
    yp3_fb_rect(fb, x, y, 1, h, color);
}

YP3_HOT void yp3_fb_frame(Yp3Framebuffer *fb, int x, int y, int w, int h,
                  uint16_t outer, uint16_t inner, uint16_t shadow)
{
    if (w < 4 || h < 4)
        return;
    /* Thin two-pixel bevel: bright top/left, dark bottom/right, with a
     * restrained inner line.  This is much closer to the classic menu
     * windows than a thick card-style border. */
    yp3_fb_hline(fb, x + 1, y, w - 2, outer);
    yp3_fb_hline(fb, x + 1, y + h - 1, w - 2, shadow);
    yp3_fb_vline(fb, x, y + 1, h - 2, outer);
    yp3_fb_vline(fb, x + w - 1, y + 1, h - 2, shadow);
    yp3_fb_hline(fb, x + 2, y + 1, w - 4, inner);
    yp3_fb_hline(fb, x + 2, y + h - 2, w - 4, shadow);
    yp3_fb_vline(fb, x + 1, y + 2, h - 4, inner);
    yp3_fb_vline(fb, x + w - 2, y + 2, h - 4, shadow);
    yp3_fb_pixel(fb, x + 1, y + 1, outer);
    yp3_fb_pixel(fb, x + w - 2, y + 1, inner);
    yp3_fb_pixel(fb, x + 1, y + h - 2, inner);
    yp3_fb_pixel(fb, x + w - 2, y + h - 2, shadow);
}

YP3_HOT void yp3_fb_window(Yp3Framebuffer *fb, int x, int y, int w, int h)
{
    /* PS1-style window rebuilt from materia-ui tokens: near-black blue
     * ground, four radial corner glows over a 135-degree falloff, and a
     * thin two-pixel silver bevel.  All colors are computed in RGB565;
     * no backdrop bitmap or extra framebuffer is needed. */
    uint16_t light = yp3_rgb565(236, 238, 242);
    uint16_t mid = yp3_rgb565(152, 154, 168);
    uint16_t slope = yp3_rgb565(126, 128, 138);
    uint16_t inner = yp3_rgb565(68, 70, 108);
    uint16_t shadow = yp3_rgb565(24, 26, 72);
    uint16_t outer = yp3_rgb565(16, 16, 22);
    if (w < 8 || h < 8)
        return;
    Yp3Rect bounds = draw_bounds(fb, x, y, w, h);
    if (bounds.w <= 0 || bounds.h <= 0)
        return;
#ifdef MATERIA_PERF
    uint32_t perf_start = materia_perf_start();
#endif
    /* Same four-corner falloff, incremental fixed point: the reference
     * form did 4 divisions by 65025 per pixel. Blue is accumulated in
     * 5-bit units (8.8 fixed point); result differs by at most 1 LSB. */
    int u0 = (bounds.x - x) * 256 / (w - 1);
    int ustep = 256 / (w - 1);
    fb->draw_calls++;
    for (int py = bounds.y; py < bounds.y + bounds.h; ++py) {
        int v = (py - y) * 256 / (h - 1);
        int a = 152 * (256 - v) + 40 * v;  /* left edge weight x256 */
        int b = 72 * (256 - v) + 8 * v;    /* right edge weight x256 */
        /* blue8 = 24 + (a*(256-u) + b*u) / 65536, in 0..176;
           blue5 = blue8 * 31 / 255 ~= blue8 >> 3 (<=1 LSB diff) */
        int acc = (24 << 8) + ((a * (256 - u0) + b * u0) >> 8);
        int step = (b - a) * ustep >> 8;
        uint16_t *row = &fb->px[py * YP3_LCD_WIDTH + bounds.x];
        for (int i = 0; i < bounds.w; ++i) {
            int blue = acc >> 8;
            if (blue > 176) blue = 176;
            row[i] = lcd_pixel((uint16_t)(blue >> 3));
            acc += step;
        }
    }
    fb->pixels_written += bounds.w * bounds.h;
    dirty_union(fb, bounds.x, bounds.y, bounds.w, bounds.h);

    /* Thin smooth bevel: light top/left, mid bottom/right, one inner
     * shadow line, radius-2 corners. */
    yp3_fb_hline(fb, x + 2, y, w - 4, slope);
    yp3_fb_hline(fb, x + 1, y + 1, w - 2, light);
    yp3_fb_hline(fb, x + 2, y + 2, w - 4, inner);
    yp3_fb_hline(fb, x + 2, y + h - 3, w - 4, shadow);
    yp3_fb_hline(fb, x + 1, y + h - 2, w - 2, mid);
    yp3_fb_hline(fb, x + 2, y + h - 1, w - 4, outer);
    yp3_fb_vline(fb, x, y + 2, h - 4, slope);
    yp3_fb_vline(fb, x + 1, y + 1, h - 2, light);
    yp3_fb_vline(fb, x + 2, y + 2, h - 4, inner);
    yp3_fb_vline(fb, x + w - 3, y + 2, h - 4, shadow);
    yp3_fb_vline(fb, x + w - 2, y + 1, h - 2, mid);
    yp3_fb_vline(fb, x + w - 1, y + 2, h - 4, outer);
    yp3_fb_pixel(fb, x + 1, y + 1, light);
    yp3_fb_pixel(fb, x + w - 2, y + 1, mid);
    yp3_fb_pixel(fb, x + 1, y + h - 2, mid);
    yp3_fb_pixel(fb, x + w - 2, y + h - 2, shadow);
#ifdef MATERIA_PERF
    materia_perf_end(MATERIA_WINDOW, perf_start);
#endif
}

#ifndef MATERIA_DEVICE
static void put_u16le(FILE *f, unsigned v)
{
    fputc((int)(v & 255u), f);
    fputc((int)((v >> 8) & 255u), f);
}

static void put_u32le(FILE *f, uint32_t v)
{
    fputc((int)(v & 255u), f);
    fputc((int)((v >> 8) & 255u), f);
    fputc((int)((v >> 16) & 255u), f);
    fputc((int)((v >> 24) & 255u), f);
}

int yp3_fb_write_bmp(const Yp3Framebuffer *fb, const char *path, int scale)
{
    FILE *f;
    int width, height, row_bytes, image_bytes, x, y, sx, sy;
    if (scale < 1) scale = 1;
    if (scale > 8) scale = 8;
    width = YP3_LCD_WIDTH * scale;
    height = YP3_LCD_HEIGHT * scale;
    row_bytes = ((width * 3 + 3) / 4) * 4;
    image_bytes = row_bytes * height;
    f = fopen(path, "wb");
    if (!f)
        return -1;
    fputs("BM", f);
    put_u32le(f, (uint32_t)(54 + image_bytes));
    put_u16le(f, 0);
    put_u16le(f, 0);
    put_u32le(f, 54);
    put_u32le(f, 40);
    put_u32le(f, (uint32_t)width);
    put_u32le(f, (uint32_t)height);
    put_u16le(f, 1);
    put_u16le(f, 24);
    put_u32le(f, 0);
    put_u32le(f, (uint32_t)image_bytes);
    put_u32le(f, 2835);
    put_u32le(f, 2835);
    put_u32le(f, 0);
    put_u32le(f, 0);
    for (y = YP3_LCD_HEIGHT - 1; y >= 0; y--) {
        for (sy = 0; sy < scale; sy++) {
            int written = 0;
            for (x = 0; x < YP3_LCD_WIDTH; x++) {
                uint16_t c = yp3_fb_get_pixel(fb, x, y);
                uint8_t r = (uint8_t)(((c >> 11) & 31) * 255 / 31);
                uint8_t g = (uint8_t)(((c >> 5) & 63) * 255 / 63);
                uint8_t b = (uint8_t)((c & 31) * 255 / 31);
                for (sx = 0; sx < scale; sx++) {
                    fputc(b, f);
                    fputc(g, f);
                    fputc(r, f);
                    written += 3;
                }
            }
            while (written < row_bytes) {
                fputc(0, f);
                written++;
            }
        }
    }
    if (fclose(f) != 0)
        return -1;
    return 0;
}
#endif /* host screenshot writer */
