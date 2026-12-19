#include "yp3ff7.h"

#include <stdio.h>
#include <string.h>

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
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

void yp3_fb_pixel(Yp3Framebuffer *fb, int x, int y, uint16_t color)
{
    if ((unsigned)x >= YP3_LCD_WIDTH || (unsigned)y >= YP3_LCD_HEIGHT)
        return;
    fb->px[y * YP3_LCD_WIDTH + x] = color;
    fb->pixels_written++;
    dirty_union(fb, x, y, 1, 1);
}

uint16_t yp3_fb_get_pixel(const Yp3Framebuffer *fb, int x, int y)
{
    if ((unsigned)x >= YP3_LCD_WIDTH || (unsigned)y >= YP3_LCD_HEIGHT)
        return 0;
    return fb->px[y * YP3_LCD_WIDTH + x];
}

void yp3_fb_rect(Yp3Framebuffer *fb, int x, int y, int w, int h, uint16_t color)
{
    int x0 = clampi(x, 0, YP3_LCD_WIDTH);
    int y0 = clampi(y, 0, YP3_LCD_HEIGHT);
    int x1 = clampi(x + w, 0, YP3_LCD_WIDTH);
    int y1 = clampi(y + h, 0, YP3_LCD_HEIGHT);
    int yy;
    fb->draw_calls++;
    for (yy = y0; yy < y1; yy++) {
        uint16_t *row = &fb->px[yy * YP3_LCD_WIDTH];
        int xx;
        for (xx = x0; xx < x1; xx++)
            row[xx] = color;
    }
    if (x1 > x0 && y1 > y0) {
        fb->pixels_written += (uint32_t)((x1 - x0) * (y1 - y0));
        dirty_union(fb, x0, y0, x1 - x0, y1 - y0);
    }
}

static void unpack565(uint16_t c, int *r, int *g, int *b)
{
    *r = (c >> 11) & 31;
    *g = (c >> 5) & 63;
    *b = c & 31;
}

void yp3_fb_gradient_rect(Yp3Framebuffer *fb, int x, int y, int w, int h,
                          uint16_t top_left, uint16_t bottom_right)
{
    int r0, g0, b0, r1, g1, b1;
    int xx, yy;
    if (w <= 0 || h <= 0)
        return;
    unpack565(top_left, &r0, &g0, &b0);
    unpack565(bottom_right, &r1, &g1, &b1);
    fb->draw_calls++;
    for (yy = 0; yy < h; yy++) {
        for (xx = 0; xx < w; xx++) {
            /* Diagonal gradient, like the classic menu windows.  The
             * division is per-pixel in the simulator; a device port
             * should precompute one row LUT (160 entries) in flash. */
            int t = (xx * 255 / (w > 1 ? w - 1 : 1) +
                     yy * 255 / (h > 1 ? h - 1 : 1)) / 2;
            int r = r0 + (r1 - r0) * t / 255;
            int g = g0 + (g1 - g0) * t / 255;
            int b = b0 + (b1 - b0) * t / 255;
            int px = x + xx;
            int py = y + yy;
            if ((unsigned)px < YP3_LCD_WIDTH && (unsigned)py < YP3_LCD_HEIGHT) {
                fb->px[py * YP3_LCD_WIDTH + px] =
                    (uint16_t)((r << 11) | (g << 5) | b);
                fb->pixels_written++;
            }
        }
    }
    dirty_union(fb, x, y, w, h);
}

void yp3_fb_hline(Yp3Framebuffer *fb, int x, int y, int w, uint16_t color)
{
    yp3_fb_rect(fb, x, y, w, 1, color);
}

void yp3_fb_vline(Yp3Framebuffer *fb, int x, int y, int h, uint16_t color)
{
    yp3_fb_rect(fb, x, y, 1, h, color);
}

void yp3_fb_frame(Yp3Framebuffer *fb, int x, int y, int w, int h,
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

void yp3_fb_window(Yp3Framebuffer *fb, int x, int y, int w, int h)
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
    int xx, yy;
    if (w < 8 || h < 8)
        return;
    fb->draw_calls++;
    for (yy = 0; yy < h; yy++) {
        int v = h > 1 ? yy * 255 / (h - 1) : 0;
        for (xx = 0; xx < w; xx++) {
            int u = w > 1 ? xx * 255 / (w - 1) : 0;
            int px = x + xx;
            int py = y + yy;
            /* Corner weights approximate the CSS radial gradients:
             * TL strongest, then TR, BL, and BR darkest. */
            int blue = 24
                + (152 * (255 - u) * (255 - v)) / 65025
                + (72 * u * (255 - v)) / 65025
                + (40 * (255 - u) * v) / 65025
                + (8 * u * v) / 65025;
            if ((unsigned)px < YP3_LCD_WIDTH &&
                (unsigned)py < YP3_LCD_HEIGHT) {
                fb->px[py * YP3_LCD_WIDTH + px] =
                    yp3_rgb565(0, 0, blue > 176 ? 176 : blue);
                fb->pixels_written++;
            }
        }
    }
    dirty_union(fb, x, y, w, h);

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
}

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
                uint16_t c = fb->px[y * YP3_LCD_WIDTH + x];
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
