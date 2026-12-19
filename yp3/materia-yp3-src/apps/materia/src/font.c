#include "../include/yp3ff7.h"
#ifdef MATERIA_PERF
#include "../device/perf.h"
#endif

#ifndef MATERIA_DEVICE
#include <stdio.h>
#endif
#include <stdlib.h>
#include <string.h>

#include "font_data.inc"
#include "materia_assets.inc"

typedef struct {
    uint32_t codepoint;
    uint8_t width;
    uint8_t height;
    int8_t x_offset;
    int8_t y_offset;
    uint8_t rows[16];
} BdfGlyph;


#ifdef MATERIA_DEVICE
#include "../device/font_asset.inc"
static const int bdf_ascent = 6;
#else
static BdfGlyph *bdf_glyphs;
static size_t bdf_count;
static size_t bdf_capacity;
static int bdf_ascent = 6;
#endif

uint32_t yp3_utf8_next(const char **cursor)
{
    const unsigned char *s = (const unsigned char *)*cursor;
    uint32_t cp;
    int extra, i;
    if (!s || !*s)
        return 0;
    if (*s < 0x80) {
        *cursor = (const char *)(s + 1);
        return *s;
    }
    if ((*s & 0xe0) == 0xc0) { cp = *s & 0x1f; extra = 1; }
    else if ((*s & 0xf0) == 0xe0) { cp = *s & 0x0f; extra = 2; }
    else if ((*s & 0xf8) == 0xf0) { cp = *s & 0x07; extra = 3; }
    else {
        *cursor = (const char *)(s + 1);
        return 0xfffd;
    }
    for (i = 1; i <= extra; i++) {
        if ((s[i] & 0xc0) != 0x80) {
            *cursor = (const char *)(s + 1);
            return 0xfffd;
        }
        cp = (cp << 6) | (s[i] & 0x3f);
    }
    *cursor = (const char *)(s + extra + 1);
    return cp;
}

static int glyph_width(uint32_t cp)
{
    if (cp >= 32 && cp < 127)
        return reactor7_advance[cp - 32];
    if (cp < 128)
        return 6;
    return 8; /* Misaki keeps ink inside 7x7, leaving natural spacing */
}

int yp3_text_width(const char *text)
{
    int width = 0;
    const char *p = text;
    uint32_t cp;
    if (!text)
        return 0;
    while ((cp = yp3_utf8_next(&p)) != 0)
        width += glyph_width(cp);
    return width;
}

static const uint8_t *builtin_glyph(uint32_t cp, int *width)
{
    size_t i;
    if (cp >= 32 && cp < 127) {
        *width = 8;
        return NULL; /* handled by the 2-bit alpha Reactor7 path */
    }
    for (i = 0; i < sizeof(font_japanese) / sizeof(font_japanese[0]); i++) {
        if (font_japanese[i].codepoint == cp) {
            *width = 8;
            return font_japanese[i].rows;
        }
    }
    *width = 8;
    return NULL;
}

static const BdfGlyph *bdf_lookup(uint32_t cp)
{
#ifdef MATERIA_DEVICE
    static BdfGlyph glyph;
    size_t lo = 0, hi = sizeof(glyph_records) / sizeof(glyph_records[0]);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const uint8_t *record = glyph_records[mid];
        uint32_t codepoint = record[0] | (record[1] << 8);
        if (codepoint < cp)
            lo = mid + 1;
        else if (codepoint > cp)
            hi = mid;
        else {
            const int8_t *box = boxes[record[2]];
            glyph.width = box[0];
            glyph.height = box[1];
            glyph.x_offset = box[2];
            glyph.y_offset = box[3];
            memcpy(glyph.rows, record + 3, 8);
            return &glyph;
        }
    }
    return NULL;
#else
    size_t lo = 0, hi = bdf_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (bdf_glyphs[mid].codepoint < cp)
            lo = mid + 1;
        else if (bdf_glyphs[mid].codepoint > cp)
            hi = mid;
        else
            return &bdf_glyphs[mid];
    }
    return NULL;
#endif
}

static void draw_missing(Yp3Framebuffer *fb, int x, int y, uint16_t color,
                         int clip_x, int clip_w)
{
    int xx, yy;
    for (yy = 1; yy < 7; yy++) {
        for (xx = 1; xx < 7; xx++) {
            if (xx == 1 || xx == 6 || yy == 1 || yy == 6) {
                int px = x + xx;
                if (px >= clip_x && px < clip_x + clip_w)
                    yp3_fb_pixel(fb, px, y + yy, color);
            }
        }
    }
}

static int font_style = 0;

void yp3_font_set_style(int style)
{
    font_style = style < 0 ? 0 : style > 2 ? 2 : style;
}

YP3_HOT int yp3_draw_text(Yp3Framebuffer *fb, int x, int y, const char *text,
                  uint16_t color, int clip_x, int clip_w)
{
    const char *p = text;
    uint32_t cp;
    int start_x = x;
    if (!text)
        return 0;
    if (clip_w <= 0) {
        clip_x = 0;
        clip_w = YP3_LCD_WIDTH;
    }
    if (!yp3_fb_intersects(fb, clip_x, y - 16, clip_w, 48))
        return 0;
    while ((cp = yp3_utf8_next(&p)) != 0) {
        int width = glyph_width(cp);
        if (x + 8 <= clip_x) { x += width; continue; }
        const BdfGlyph *bdf = cp >= 128 ? bdf_lookup(cp) : NULL;
        int row, col;
        if (bdf) {
            int draw_h = bdf->height > 16 ? 16 : bdf->height;
            int top = y + bdf_ascent - bdf->y_offset - bdf->height;
            for (row = 0; row < draw_h; row++) {
                for (col = 0; col < bdf->width && col < 8; col++) {
                    if (bdf->rows[row] & (1u << (7 - col))) {
                        int px = x + bdf->x_offset + col;
                        if (px >= clip_x && px < clip_x + clip_w)
                            yp3_fb_pixel(fb, px, top + row, color);
                    }
                }
            }
        } else if (cp >= 32 && cp < 127) {
            /* Reactor7 as 2-bit alpha: smooth PS1-style edges without
             * artificial bolding.  95 glyphs x 10 rows x 2 bytes. */
            const uint16_t *rows = reactor7_glyphs[cp - 32];
            int fr = (color >> 11) & 31;
            int fg = (color >> 5) & 63;
            int fb_ = color & 31;
            for (row = 0; row < 10; row++) {
                if (!yp3_fb_intersects(fb, x, y + row, 8, 1))
                    continue;
                for (col = 0; col < 8; col++) {
                    int alpha = (rows[row] >> (14 - col * 2)) & 3;
                    /* Style 0 crisp: any coverage becomes solid.
                     * Style 1 soft: keep 2-bit alpha (PS1 smooth).
                     * Style 2 thin: only strong coverage, so dense
                     * glyphs crush less at the cost of faint strokes. */
                    if (font_style == 0)
                        alpha = alpha >= 1 ? 3 : 0;
                    else if (font_style == 2)
                        alpha = alpha >= 2 ? 3 : 0;
                    int px = x + col;
                    if (alpha && px >= clip_x && px < clip_x + clip_w) {
                        if (alpha == 3) {
                            yp3_fb_pixel(fb, px, y + row, color);
                            continue;
                        }
                        uint16_t bg = yp3_fb_get_pixel(fb, px, y + row);
                        int br = (bg >> 11) & 31;
                        int bgc = (bg >> 5) & 63;
                        int bb = bg & 31;
                        uint16_t mixed = (uint16_t)(
                            (((br * (3 - alpha) + fr * alpha) / 3) << 11) |
                            (((bgc * (3 - alpha) + fg * alpha) / 3) << 5) |
                            ((bb * (3 - alpha) + fb_ * alpha) / 3));
                        yp3_fb_pixel(fb, px, y + row, mixed);
                    }
                }
            }
        } else {
            int glyph_w = width;
            const uint8_t *rows = builtin_glyph(cp, &glyph_w);
            if (!rows) {
                draw_missing(fb, x, y, color, clip_x, clip_w);
            } else {
                for (row = 0; row < 8; row++) {
                    for (col = 0; col < glyph_w; col++) {
                        if (rows[row] & (1u << (7 - col))) {
                            int px = x + col;
                            if (px >= clip_x && px < clip_x + clip_w)
                                yp3_fb_pixel(fb, px, y + row, color);
                        }
                    }
                }
            }
        }
        x += width;
        if (x >= clip_x + clip_w + 8)
            break;
    }
    return x - start_x;
}

YP3_HOT int yp3_draw_text_shadow(Yp3Framebuffer *fb, int x, int y, const char *text,
                         uint16_t color, int clip_x, int clip_w)
{
#ifdef MATERIA_PERF
    uint32_t perf_start = materia_perf_start();
#endif
    yp3_draw_text(fb, x + 1, y + 1, text, yp3_rgb565(0, 0, 32), clip_x, clip_w);
    int width = yp3_draw_text(fb, x, y, text, color, clip_x, clip_w);
#ifdef MATERIA_PERF
    materia_perf_end(MATERIA_TEXT, perf_start);
#endif
    return width;
}

#ifndef MATERIA_DEVICE
static int cmp_bdf(const void *a, const void *b)
{
    uint32_t ca = ((const BdfGlyph *)a)->codepoint;
    uint32_t cb = ((const BdfGlyph *)b)->codepoint;
    return (ca > cb) - (ca < cb);
}

static int hex_value(const char *s)
{
    int v = 0;
    while (*s) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
        else break;
        v = (v << 4) | d;
        s++;
    }
    return v;
}

/* Minimal BDF reader for the simulator.  It accepts the common
 * ENCODING/BBX/BITMAP form used by Misaki and k8x12.  On the device,
 * Rockbox's .fnt glyph cache is the intended equivalent; this loader
 * exists so arbitrary Japanese titles can be checked on PC today. */
int yp3_font_load_bdf(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[512];
    BdfGlyph current;
    bool in_bitmap = false;
    int bitmap_row = 0;
    if (!f)
        return -1;
    yp3_font_clear_bdf();
    bdf_ascent = 6;
    memset(&current, 0, sizeof(current));
    current.width = 8;
    current.height = 8;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "STARTCHAR", 9) == 0) {
            memset(&current, 0, sizeof(current));
            current.width = 8;
            current.height = 8;
            in_bitmap = false;
            bitmap_row = 0;
        } else if (strncmp(line, "FONT_ASCENT", 11) == 0) {
            bdf_ascent = atoi(line + 11);
            if (bdf_ascent < 0 || bdf_ascent > 16)
                bdf_ascent = 6;
        } else if (strncmp(line, "ENCODING", 8) == 0) {
            current.codepoint = (uint32_t)strtol(line + 8, NULL, 10);
        } else if (strncmp(line, "BBX", 3) == 0) {
            int w = 8, h = 8, xo = 0, yo = 0;
            if (sscanf(line + 3, "%d %d %d %d", &w, &h, &xo, &yo) >= 2) {
                current.width = (uint8_t)(w < 0 ? 0 : (w > 8 ? 8 : w));
                current.height = (uint8_t)(h < 0 ? 0 : (h > 16 ? 16 : h));
                current.x_offset = (int8_t)xo;
                current.y_offset = (int8_t)yo;
            }
        } else if (strncmp(line, "BITMAP", 6) == 0) {
            in_bitmap = true;
            bitmap_row = 0;
        } else if (strncmp(line, "ENDCHAR", 7) == 0) {
            if (current.codepoint != 0) {
                if (bdf_count == bdf_capacity) {
                    size_t next = bdf_capacity ? bdf_capacity * 2 : 1024;
                    BdfGlyph *grown = (BdfGlyph *)realloc(bdf_glyphs, next * sizeof(*grown));
                    if (!grown) {
                        fclose(f);
                        yp3_font_clear_bdf();
                        return -1;
                    }
                    bdf_glyphs = grown;
                    bdf_capacity = next;
                }
                bdf_glyphs[bdf_count++] = current;
            }
            in_bitmap = false;
        } else if (in_bitmap && bitmap_row < 16) {
            int value = hex_value(line);
            /* BDF rows are byte-aligned.  For 8px fonts the first byte
             * is the row; for wider fonts keep the leftmost byte. */
            if (current.width > 8)
                value >>= 8;
            current.rows[bitmap_row++] = (uint8_t)value;
        }
    }
    fclose(f);
    if (bdf_count > 1)
        qsort(bdf_glyphs, bdf_count, sizeof(*bdf_glyphs), cmp_bdf);
    return bdf_count > 0 ? 0 : -1;
}

void yp3_font_clear_bdf(void)
{
    free(bdf_glyphs);
    bdf_glyphs = NULL;
    bdf_count = 0;
    bdf_capacity = 0;
}

size_t yp3_font_bdf_glyph_count(void)
{
    return bdf_count;
}

#endif

size_t yp3_font_builtin_bytes(void)
{
    return sizeof(font_ascii) + sizeof(font_japanese);
}

size_t yp3_font_bdf_memory_bytes(void)
{
#ifdef MATERIA_DEVICE
    return sizeof(BdfGlyph);
#else
    return bdf_capacity * sizeof(BdfGlyph);
#endif
}


YP3_HOT void yp3_draw_materia_cursor(Yp3Framebuffer *fb, int x, int y)
{
    int row, col;
    for (row = 0; row < 11; row++) {
        for (col = 0; col < 18; col++) {
            if (materia_cursor[row * 18 + col])
                yp3_fb_pixel(fb, x + col + 1, y + row + 1,
                             yp3_rgb565(0, 0, 0));
        }
    }
    for (row = 0; row < 11; row++) {
        for (col = 0; col < 18; col++) {
            uint16_t color = materia_cursor[row * 18 + col];
            if (color)
                yp3_fb_pixel(fb, x + col, y + row, color);
        }
    }
}
