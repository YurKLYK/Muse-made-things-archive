/* Embedded album-art extraction and bounded RGB565 decoding.
 *
 * Extraction is portable C and validates every ID3 offset/size before
 * copying image bytes.  Decoding is deliberately isolated here:
 * Windows uses WIC, Linux uses libjpeg/libpng when available, and a
 * device port can replace this file without changing the UI core.
 */
#include "../include/yp3ff7.h"

#ifndef MATERIA_DEVICE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#endif

#ifdef YP3_HAVE_LIBJPEG
#include <setjmp.h>
#include <jpeglib.h>
#endif

#ifdef YP3_HAVE_LIBPNG
#include <png.h>
#endif

#define MAX_ID3_TAG_BYTES (16u * 1024u * 1024u)
#define MAX_ENCODED_ART_BYTES (8u * 1024u * 1024u)
#define MAX_ART_DIMENSION 8192
#define MAX_ART_PIXELS (64u * 1024u * 1024u)

static void copy_text(char *dst, size_t dst_size, const char *src)
{
    size_t i;
    if (!dst_size)
        return;
    if (!src)
        src = "";
    for (i = 0; i + 1 < dst_size && src[i]; i++)
        dst[i] = src[i];
    dst[i] = '\0';
}

static uint32_t read_u32be(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int read_synchsafe(const unsigned char *p, uint32_t *value)
{
    if ((p[0] | p[1] | p[2] | p[3]) & 0x80u)
        return -1;
    *value = ((uint32_t)p[0] << 21) | ((uint32_t)p[1] << 14) |
             ((uint32_t)p[2] << 7) | (uint32_t)p[3];
    return 0;
}

static int skip_id3_string(const unsigned char *data, size_t size,
                           size_t *offset, unsigned encoding)
{
    size_t i = *offset;
    if (encoding == 1 || encoding == 2) {
        while (i + 1 < size) {
            if (data[i] == 0 && data[i + 1] == 0) {
                *offset = i + 2;
                return 0;
            }
            i += 2;
        }
        return -1;
    }
    while (i < size) {
        if (data[i] == 0) {
            *offset = i + 1;
            return 0;
        }
        i++;
    }
    return -1;
}

static int parse_picture_frame(const unsigned char *data, size_t size,
                               bool pic_frame, size_t *image_offset,
                               char *mime, size_t mime_size)
{
    size_t offset;
    unsigned encoding;
    if (size < 8)
        return -1;
    encoding = data[0];
    if (encoding > 3)
        return -1;
    offset = 1;
    if (pic_frame) {
        char format[4];
        memcpy(format, data + offset, 3);
        format[3] = '\0';
        offset += 3;
        if (strcmp(format, "JPG") == 0 || strcmp(format, "jpg") == 0)
            copy_text(mime, mime_size, "image/jpeg");
        else if (strcmp(format, "PNG") == 0 || strcmp(format, "png") == 0)
            copy_text(mime, mime_size, "image/png");
        else
            copy_text(mime, mime_size, "application/octet-stream");
    } else {
        size_t start = offset;
        size_t len;
        while (offset < size && data[offset] != 0)
            offset++;
        if (offset >= size || offset - start > 127)
            return -1;
        len = offset - start;
        if (mime && mime_size) {
            if (len >= mime_size)
                len = mime_size - 1;
            memcpy(mime, data + start, len);
            mime[len] = '\0';
        }
        offset++; /* MIME terminator */
    }
    if (offset >= size)
        return -1;
    offset++; /* picture type */
    if (skip_id3_string(data, size, &offset, encoding) != 0)
        return -1;
    if (offset >= size)
        return -1;
    *image_offset = offset;
    return 0;
}

int yp3_album_art_extract(const char *path, unsigned char **encoded,
                          size_t *encoded_size, char *mime,
                          size_t mime_size)
{
    FILE *f;
    long file_size_long;
    uint64_t file_size;
    unsigned char header[10];
    uint32_t tag_size;
    uint64_t tag_end;
    uint64_t pos;
    int version;

    if (!path || !encoded || !encoded_size)
        return -1;
    *encoded = NULL;
    *encoded_size = 0;
    copy_text(mime, mime_size, "");

    f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fseek(f, 0, SEEK_END) != 0 || (file_size_long = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0 || fread(header, 1, 10, f) != 10) {
        fclose(f);
        return -1;
    }
    file_size = (uint64_t)file_size_long;
    if (memcmp(header, "ID3", 3) != 0) {
        fclose(f);
        return -1;
    }
    version = header[3];
    if (version < 2 || version > 4 ||
        read_synchsafe(header + 6, &tag_size) != 0 ||
        tag_size > MAX_ID3_TAG_BYTES) {
        fclose(f);
        return -1;
    }
    tag_end = 10ull + tag_size;
    if (tag_end > file_size)
        tag_end = file_size;
    pos = 10;

    /* Skip an extended header when present. */
    if (version >= 3 && (header[5] & 0x40u)) {
        unsigned char ext[4];
        uint32_t ext_size;
        if (pos + 4 > tag_end || fseek(f, (long)pos, SEEK_SET) != 0 ||
            fread(ext, 1, 4, f) != 4) {
            fclose(f);
            return -1;
        }
        if (version == 4) {
            if (read_synchsafe(ext, &ext_size) != 0 || ext_size < 6) {
                fclose(f);
                return -1;
            }
            pos += ext_size;
        } else {
            ext_size = read_u32be(ext);
            if (ext_size > MAX_ID3_TAG_BYTES) {
                fclose(f);
                return -1;
            }
            pos += 4ull + ext_size;
        }
    }

    while (pos < tag_end) {
        unsigned char fh[10];
        size_t header_size = version == 2 ? 6u : 10u;
        uint32_t frame_size;
        bool is_apic;
        bool is_pic;
        if (pos + header_size > tag_end ||
            fseek(f, (long)pos, SEEK_SET) != 0 ||
            fread(fh, 1, header_size, f) != header_size)
            break;
        if (fh[0] == 0)
            break;
        if (version == 2) {
            frame_size = ((uint32_t)fh[3] << 16) |
                         ((uint32_t)fh[4] << 8) | fh[5];
            is_pic = memcmp(fh, "PIC", 3) == 0;
            is_apic = false;
        } else if (version == 4) {
            if (read_synchsafe(fh + 4, &frame_size) != 0)
                break;
            is_apic = memcmp(fh, "APIC", 4) == 0;
            is_pic = false;
        } else {
            frame_size = read_u32be(fh + 4);
            is_apic = memcmp(fh, "APIC", 4) == 0;
            is_pic = false;
        }
        if (frame_size == 0 || frame_size > MAX_ID3_TAG_BYTES ||
            pos + header_size + frame_size > tag_end ||
            pos + header_size + frame_size > file_size)
            break;

        if (is_apic || is_pic) {
            unsigned char *frame = (unsigned char *)malloc(frame_size);
            size_t image_offset = 0;
            if (!frame) {
                fclose(f);
                return -1;
            }
            if (fread(frame, 1, frame_size, f) != frame_size ||
                parse_picture_frame(frame, frame_size, is_pic,
                                    &image_offset, mime, mime_size) != 0) {
                free(frame);
                fclose(f);
                return -1;
            }
            *encoded_size = frame_size - image_offset;
            if (*encoded_size < 16 || *encoded_size > MAX_ENCODED_ART_BYTES) {
                free(frame);
                fclose(f);
                return -1;
            }
            *encoded = (unsigned char *)malloc(*encoded_size);
            if (!*encoded) {
                free(frame);
                fclose(f);
                return -1;
            }
            memcpy(*encoded, frame + image_offset, *encoded_size);
            free(frame);
            fclose(f);
            return 0;
        }
        pos += header_size + frame_size;
    }
    fclose(f);
    return -1;
}

void yp3_album_art_clear(Yp3AlbumArt *art)
{
    if (art)
        memset(art, 0, sizeof(*art));
}

static void target_dimensions(int src_w, int src_h, int *dst_w, int *dst_h)
{
    if (src_w >= src_h) {
        *dst_w = YP3_ALBUM_ART_MAX_SIZE;
        *dst_h = (int)((int64_t)YP3_ALBUM_ART_MAX_SIZE * src_h / src_w);
    } else {
        *dst_h = YP3_ALBUM_ART_MAX_SIZE;
        *dst_w = (int)((int64_t)YP3_ALBUM_ART_MAX_SIZE * src_w / src_h);
    }
    if (*dst_w < 1) *dst_w = 1;
    if (*dst_h < 1) *dst_h = 1;
}

static int valid_dimensions(int width, int height)
{
    return width > 0 && height > 0 &&
           width <= MAX_ART_DIMENSION && height <= MAX_ART_DIMENSION &&
           (uint64_t)(uint32_t)width * (uint64_t)(uint32_t)height <=
               MAX_ART_PIXELS;
}

#ifdef YP3_HAVE_LIBJPEG
/* Box-average an RGB888 image into the bounded RGB565 art buffer. */
static int resample_rgb(Yp3AlbumArt *art, const unsigned char *rgb,
                        int src_w, int src_h)
{
    int dst_w, dst_h, x, y;
    uint32_t sums[YP3_ALBUM_ART_MAX_SIZE * YP3_ALBUM_ART_MAX_SIZE * 3];
    uint16_t counts[YP3_ALBUM_ART_MAX_SIZE * YP3_ALBUM_ART_MAX_SIZE];
    if (!valid_dimensions(src_w, src_h))
        return -1;
    target_dimensions(src_w, src_h, &dst_w, &dst_h);
    memset(sums, 0, sizeof(sums));
    memset(counts, 0, sizeof(counts));
    for (y = 0; y < src_h; y++) {
        int dy = y * dst_h / src_h;
        for (x = 0; x < src_w; x++) {
            int dx = x * dst_w / src_w;
            size_t src = ((size_t)y * (size_t)src_w + (size_t)x) * 3u;
            size_t dst = (size_t)dy * YP3_ALBUM_ART_MAX_SIZE + (size_t)dx;
            sums[dst * 3] += rgb[src];
            sums[dst * 3 + 1] += rgb[src + 1];
            sums[dst * 3 + 2] += rgb[src + 2];
            if (counts[dst] < 65535)
                counts[dst]++;
        }
    }
    memset(art->pixels, 0, sizeof(art->pixels));
    for (y = 0; y < dst_h; y++) {
        for (x = 0; x < dst_w; x++) {
            size_t i = (size_t)y * YP3_ALBUM_ART_MAX_SIZE + (size_t)x;
            uint32_t count = counts[i] ? counts[i] : 1;
            art->pixels[i] = yp3_rgb565(
                (uint8_t)(sums[i * 3] / count),
                (uint8_t)(sums[i * 3 + 1] / count),
                (uint8_t)(sums[i * 3 + 2] / count));
        }
    }
    art->width = dst_w;
    art->height = dst_h;
    art->loaded = true;
    return 0;
}

#endif

#ifdef _WIN32
static int decode_with_wic(Yp3AlbumArt *art, const unsigned char *encoded,
                           size_t encoded_size)
{
    HRESULT hr;
    IWICImagingFactory *factory = NULL;
    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *converter = NULL;
    UINT src_w = 0, src_h = 0;
    int dst_w = 0, dst_h = 0;
    unsigned char *bgra = NULL;
    bool need_uninitialize = false;
    int result = -1;
    int x, y;

    hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr))
        need_uninitialize = true;
    else if (hr != RPC_E_CHANGED_MODE)
        return -1;

    hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL,
                          CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory,
                          (void **)&factory);
    if (FAILED(hr))
        goto done;
    hr = factory->lpVtbl->CreateStream(factory, &stream);
    if (FAILED(hr))
        goto done;
    hr = stream->lpVtbl->InitializeFromMemory(stream, (BYTE *)encoded,
                                              (DWORD)encoded_size);
    if (FAILED(hr))
        goto done;
    hr = factory->lpVtbl->CreateDecoderFromStream(
        factory, (IStream *)stream, NULL, WICDecodeMetadataCacheOnDemand,
        &decoder);
    if (FAILED(hr))
        goto done;
    hr = decoder->lpVtbl->GetFrame(decoder, 0, &frame);
    if (FAILED(hr))
        goto done;
    hr = frame->lpVtbl->GetSize(frame, &src_w, &src_h);
    if (FAILED(hr) || !valid_dimensions((int)src_w, (int)src_h))
        goto done;
    target_dimensions((int)src_w, (int)src_h, &dst_w, &dst_h);
    hr = factory->lpVtbl->CreateBitmapScaler(factory, &scaler);
    if (FAILED(hr))
        goto done;
    hr = scaler->lpVtbl->Initialize(scaler, (IWICBitmapSource *)frame,
                                    (UINT)dst_w, (UINT)dst_h,
                                    WICBitmapInterpolationModeFant);
    if (FAILED(hr))
        goto done;
    hr = factory->lpVtbl->CreateFormatConverter(factory, &converter);
    if (FAILED(hr))
        goto done;
    hr = converter->lpVtbl->Initialize(
        converter, (IWICBitmapSource *)scaler,
        &GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, NULL, 0.0,
        WICBitmapPaletteTypeCustom);
    if (FAILED(hr))
        goto done;
    bgra = (unsigned char *)malloc((size_t)dst_w * (size_t)dst_h * 4u);
    if (!bgra)
        goto done;
    hr = converter->lpVtbl->CopyPixels(
        converter, NULL, (UINT)(dst_w * 4),
        (UINT)((size_t)dst_w * (size_t)dst_h * 4u), bgra);
    if (FAILED(hr))
        goto done;
    memset(art->pixels, 0, sizeof(art->pixels));
    for (y = 0; y < dst_h; y++) {
        for (x = 0; x < dst_w; x++) {
            size_t src = ((size_t)y * (size_t)dst_w + (size_t)x) * 4u;
            art->pixels[y * YP3_ALBUM_ART_MAX_SIZE + x] =
                yp3_rgb565(bgra[src + 2], bgra[src + 1], bgra[src]);
        }
    }
    art->width = dst_w;
    art->height = dst_h;
    art->loaded = true;
    art->decoder_peak_bytes = encoded_size +
        (size_t)dst_w * (size_t)dst_h * 4u + YP3_ALBUM_ART_BUFFER_BYTES;
    result = 0;

done:
    free(bgra);
    if (converter) converter->lpVtbl->Release(converter);
    if (scaler) scaler->lpVtbl->Release(scaler);
    if (frame) frame->lpVtbl->Release(frame);
    if (decoder) decoder->lpVtbl->Release(decoder);
    if (stream) stream->lpVtbl->Release(stream);
    if (factory) factory->lpVtbl->Release(factory);
    if (need_uninitialize) CoUninitialize();
    return result;
}
#endif

#ifdef YP3_HAVE_LIBJPEG
struct jpeg_error_state {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
};

static void jpeg_error_exit(j_common_ptr cinfo)
{
    struct jpeg_error_state *state =
        (struct jpeg_error_state *)cinfo->err;
    longjmp(state->jump, 1);
}

static int decode_jpeg(Yp3AlbumArt *art, const unsigned char *encoded,
                       size_t encoded_size)
{
    struct jpeg_decompress_struct cinfo;
    struct jpeg_error_state error;
    unsigned char *rgb = NULL;
    int scale_denom = 1;
    int result = -1;

    memset(&cinfo, 0, sizeof(cinfo));
    cinfo.err = jpeg_std_error(&error.pub);
    error.pub.error_exit = jpeg_error_exit;
    if (setjmp(error.jump)) {
        jpeg_destroy_decompress(&cinfo);
        free(rgb);
        return -1;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, encoded, (unsigned long)encoded_size);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK ||
        !valid_dimensions((int)cinfo.image_width,
                          (int)cinfo.image_height)) {
        jpeg_destroy_decompress(&cinfo);
        return -1;
    }
    while (scale_denom < 8 &&
           ((int)cinfo.image_width / (scale_denom * 2) >=
                YP3_ALBUM_ART_MAX_SIZE ||
            (int)cinfo.image_height / (scale_denom * 2) >=
                YP3_ALBUM_ART_MAX_SIZE))
        scale_denom *= 2;
    cinfo.scale_num = 1;
    cinfo.scale_denom = (unsigned int)scale_denom;
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);
    if (cinfo.output_components != 3 ||
        cinfo.output_width > 1024 || cinfo.output_height > 1024) {
        jpeg_destroy_decompress(&cinfo);
        return -1;
    }
    rgb = (unsigned char *)malloc((size_t)cinfo.output_width *
                                  cinfo.output_height * 3u);
    if (!rgb) {
        jpeg_destroy_decompress(&cinfo);
        return -1;
    }
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = rgb + (size_t)cinfo.output_scanline *
                             cinfo.output_width * 3u;
        jpeg_read_scanlines(&cinfo, &row, 1);
    }
    result = resample_rgb(art, rgb, (int)cinfo.output_width,
                          (int)cinfo.output_height);
    art->decoder_peak_bytes = encoded_size +
        (size_t)cinfo.output_width * cinfo.output_height * 3u +
        YP3_ALBUM_ART_BUFFER_BYTES;
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    free(rgb);
    return result;
}
#endif

#ifdef YP3_HAVE_LIBPNG
typedef struct {
    const unsigned char *data;
    size_t size;
    size_t offset;
} PngMemoryReader;

static void png_memory_read(png_structp png_ptr, png_bytep out,
                            png_size_t count)
{
    PngMemoryReader *reader =
        (PngMemoryReader *)png_get_io_ptr(png_ptr);
    if (!reader || reader->offset + count > reader->size) {
        png_error(png_ptr, "truncated PNG");
        return;
    }
    memcpy(out, reader->data + reader->offset, count);
    reader->offset += count;
}

static int decode_png(Yp3AlbumArt *art, const unsigned char *encoded,
                      size_t encoded_size)
{
    png_structp png_ptr;
    png_infop info_ptr;
    PngMemoryReader reader;
    png_uint_32 width = 0, height = 0;
    int bit_depth = 0, color_type = 0;
    unsigned char *row = NULL;
    uint32_t *sums = NULL;
    uint16_t *counts = NULL;
    int dst_w = 0, dst_h = 0;
    png_uint_32 y;
    int x;
    size_t accumulator_bytes;

    png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr)
        return -1;
    info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_read_struct(&png_ptr, NULL, NULL);
        return -1;
    }
    reader.data = encoded;
    reader.size = encoded_size;
    reader.offset = 0;
    if (setjmp(png_jmpbuf(png_ptr))) {
        free(row);
        free(sums);
        free(counts);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return -1;
    }
    png_set_read_fn(png_ptr, &reader, png_memory_read);
    png_read_info(png_ptr, info_ptr);
    png_get_IHDR(png_ptr, info_ptr, &width, &height, &bit_depth,
                 &color_type, NULL, NULL, NULL);
    if (!valid_dimensions((int)width, (int)height)) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return -1;
    }
    png_set_expand(png_ptr);
    png_set_strip_16(png_ptr);
    png_set_gray_to_rgb(png_ptr);
    png_set_strip_alpha(png_ptr);
    png_read_update_info(png_ptr, info_ptr);
    if (png_get_rowbytes(png_ptr, info_ptr) < width * 3u) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return -1;
    }
    target_dimensions((int)width, (int)height, &dst_w, &dst_h);
    row = (unsigned char *)malloc((size_t)width * 3u);
    accumulator_bytes = (size_t)YP3_ALBUM_ART_MAX_SIZE *
                        YP3_ALBUM_ART_MAX_SIZE *
                        (sizeof(uint32_t) * 3u + sizeof(uint16_t));
    sums = (uint32_t *)calloc(YP3_ALBUM_ART_MAX_SIZE *
                              YP3_ALBUM_ART_MAX_SIZE * 3u,
                              sizeof(uint32_t));
    counts = (uint16_t *)calloc(YP3_ALBUM_ART_MAX_SIZE *
                                YP3_ALBUM_ART_MAX_SIZE,
                                sizeof(uint16_t));
    if (!row || !sums || !counts) {
        free(row);
        free(sums);
        free(counts);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return -1;
    }
    for (y = 0; y < height; y++) {
        int dy = (int)(y * (png_uint_32)dst_h / height);
        png_read_row(png_ptr, row, NULL);
        for (x = 0; x < (int)width; x++) {
            int dx = x * dst_w / (int)width;
            size_t dst = (size_t)dy * YP3_ALBUM_ART_MAX_SIZE + (size_t)dx;
            sums[dst * 3] += row[x * 3];
            sums[dst * 3 + 1] += row[x * 3 + 1];
            sums[dst * 3 + 2] += row[x * 3 + 2];
            if (counts[dst] < 65535)
                counts[dst]++;
        }
    }
    memset(art->pixels, 0, sizeof(art->pixels));
    for (y = 0; y < (png_uint_32)dst_h; y++) {
        for (x = 0; x < dst_w; x++) {
            size_t i = (size_t)y * YP3_ALBUM_ART_MAX_SIZE + (size_t)x;
            uint32_t count = counts[i] ? counts[i] : 1;
            art->pixels[i] = yp3_rgb565(
                (uint8_t)(sums[i * 3] / count),
                (uint8_t)(sums[i * 3 + 1] / count),
                (uint8_t)(sums[i * 3 + 2] / count));
        }
    }
    art->width = dst_w;
    art->height = dst_h;
    art->loaded = true;
    art->decoder_peak_bytes = encoded_size + (size_t)width * 3u +
        accumulator_bytes + YP3_ALBUM_ART_BUFFER_BYTES;
    free(row);
    free(sums);
    free(counts);
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    return 0;
}
#endif

static int decode_encoded(Yp3AlbumArt *art, const unsigned char *encoded,
                          size_t encoded_size)
{
    bool is_jpeg = encoded_size >= 3 && encoded[0] == 0xff &&
                   encoded[1] == 0xd8 && encoded[2] == 0xff;
    bool is_png = encoded_size >= 8 &&
                  memcmp(encoded, "\x89PNG\r\n\x1a\n", 8) == 0;
    if (!is_jpeg && !is_png)
        return -1;
#ifdef _WIN32
    return decode_with_wic(art, encoded, encoded_size);
#else
#ifdef YP3_HAVE_LIBJPEG
    if (is_jpeg)
        return decode_jpeg(art, encoded, encoded_size);
#endif
#ifdef YP3_HAVE_LIBPNG
    if (is_png)
        return decode_png(art, encoded, encoded_size);
#endif
    (void)art;
    return -1;
#endif
}

int yp3_album_art_load_for_track(Yp3AlbumArt *art, const char *path)
{
    unsigned char *encoded = NULL;
    size_t encoded_size = 0;
    char mime[64];
    int result;
    if (!art || !path)
        return -1;
    yp3_album_art_clear(art);
    copy_text(art->source_path, sizeof(art->source_path), path);
    if (yp3_album_art_extract(path, &encoded, &encoded_size,
                              mime, sizeof(mime)) != 0)
        return -1;
    art->encoded_bytes = encoded_size;
    art->decoder_peak_bytes = encoded_size + YP3_ALBUM_ART_BUFFER_BYTES;
    result = decode_encoded(art, encoded, encoded_size);
    free(encoded);
    if (result != 0) {
        art->loaded = false;
        art->width = 0;
        art->height = 0;
    }
    return result;
}

#endif /* host album art decoders */

void yp3_album_art_draw(Yp3Framebuffer *fb, const Yp3AlbumArt *art,
                        int x, int y, int size)
{
    int draw_w, draw_h, draw_x, draw_y, xx, yy;
    if (size < 8)
        size = 8;
    if (size > YP3_ALBUM_ART_MAX_SIZE)
        size = YP3_ALBUM_ART_MAX_SIZE;
    draw_x = x + (YP3_ALBUM_ART_MAX_SIZE - size) / 2;
    draw_y = y + (YP3_ALBUM_ART_MAX_SIZE - size) / 2;
    yp3_fb_gradient_rect(fb, draw_x, draw_y, size, size,
                         yp3_rgb565(0, 16, 80), yp3_rgb565(64, 0, 96));
    if (art && art->loaded && art->width > 0 && art->height > 0) {
        draw_w = size;
        draw_h = size;
        if (art->width > art->height)
            draw_h = size * art->height / art->width;
        else if (art->height > art->width)
            draw_w = size * art->width / art->height;
        if (draw_w < 1) draw_w = 1;
        if (draw_h < 1) draw_h = 1;
        draw_x += (size - draw_w) / 2;
        draw_y += (size - draw_h) / 2;
        for (yy = 0; yy < draw_h; yy++) {
            int sy = yy * art->height / draw_h;
            for (xx = 0; xx < draw_w; xx++) {
                int sx = xx * art->width / draw_w;
                yp3_fb_pixel(fb, draw_x + xx, draw_y + yy,
                             art->pixels[sy * YP3_ALBUM_ART_MAX_SIZE + sx]);
            }
        }
    } else {
        /* Lightweight default jacket: a simple eighth-note motif. */
        int cx = draw_x + size / 2;
        int cy = draw_y + size / 2;
        uint16_t white = yp3_rgb565(240, 240, 240);
        uint16_t cyan = yp3_rgb565(112, 216, 240);
        yp3_fb_rect(fb, cx + 4, cy - 13, 3, 20, white);
        yp3_fb_rect(fb, cx + 4, cy - 13, 10, 4, cyan);
        yp3_fb_rect(fb, cx - 7, cy + 5, 12, 7, white);
        yp3_fb_rect(fb, cx - 5, cy + 3, 10, 3, white);
        yp3_fb_pixel(fb, draw_x + 7, draw_y + 8, cyan);
        yp3_fb_pixel(fb, draw_x + size - 9, draw_y + 11, white);
        yp3_fb_pixel(fb, draw_x + 10, draw_y + size - 9, white);
    }
    yp3_fb_frame(fb, x + (YP3_ALBUM_ART_MAX_SIZE - size) / 2,
                 y + (YP3_ALBUM_ART_MAX_SIZE - size) / 2, size, size,
                 yp3_rgb565(232, 232, 232), yp3_rgb565(144, 152, 168),
                 yp3_rgb565(32, 40, 56));
}
