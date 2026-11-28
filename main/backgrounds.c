/*
 * Background images: JPEG files in BACKGROUNDS_DIR, decoded with esp_new_jpeg (the
 * simulator has a stand-in with the same calls).
 *
 * Large photos are scaled down by the decoder itself to about the size that covers the
 * screen, so a 12-megapixel photo never has to fit in memory at full size. The result is
 * then cropped to the screen's aspect and resampled (bilinear) to the exact size.
 */

#include "backgrounds.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"

static const char *TAG = "backgrounds";

#define NAME_MAX_LEN 64
#define FILE_MAX     (16 * 1024 * 1024)      /* a JPEG larger than this is refused */
#define DECODED_MAX  (12 * 1024 * 1024)      /* RGB565 bytes after the decoder's scaling */

static bool is_jpeg(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || name[0] == '.' || strpbrk(name, ";=")) {     /* ; and = separate ui.backgrounds */
        return false;
    }
    char ext[6] = "";
    for (int i = 0; i < 5 && dot[i + 1]; i++) {
        ext[i] = (char)tolower((unsigned char)dot[i + 1]);
    }
    return strcmp(ext, "jpg") == 0 || strcmp(ext, "jpeg") == 0;
}

static int name_cmp(const void *a, const void *b)
{
    return strcasecmp((const char *)a, (const char *)b);
}

int backgrounds_list(char (*names)[NAME_MAX_LEN], int max)
{
    if (!sdcard_mounted() && sdcard_mount() != ESP_OK) {
        return 0;
    }
    DIR *dir = opendir(BACKGROUNDS_DIR);
    if (!dir) {
        return 0;
    }
    int n = 0;
    struct dirent *e;
    while (n < max && (e = readdir(dir)) != NULL) {
        if (e->d_type != DT_DIR && is_jpeg(e->d_name) && strlen(e->d_name) < NAME_MAX_LEN) {
            snprintf(names[n++], NAME_MAX_LEN, "%.63s", e->d_name);
        }
    }
    closedir(dir);
    qsort(names, (size_t)n, NAME_MAX_LEN, name_cmp);
    return n;
}

static uint8_t *read_file(const char *path, size_t *len, char *err, size_t err_size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, err_size, "File not found");
        return NULL;
    }
    uint8_t *buf = NULL;
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) {
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
    }
    if (size <= 0 || size > FILE_MAX) {
        snprintf(err, err_size, size > FILE_MAX ? "File larger than 16 MB" : "Empty file");
    } else if (!(buf = heap_caps_malloc((size_t)size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))) {
        snprintf(err, err_size, "Out of memory");
    } else if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
        snprintf(err, err_size, "Read error");
        free(buf);
        buf = NULL;
    }
    fclose(f);
    *len = (size_t)size;
    return buf;
}

static int round8(double v)
{
    int r = ((int)(v + 7.999)) & ~7;
    return r < 8 ? 8 : r;
}

/* Decode, scaled by the decoder to at least sw x sh (0: no scaling). */
static uint16_t *decode(uint8_t *jpg, size_t len, int *w, int *h, int dst_w, int dst_h, char *err,
                        size_t err_size)
{
    jpeg_dec_handle_t dec = NULL;
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;

    /* Read the size first, with a decoder that does not scale. */
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) {
        snprintf(err, err_size, "Decoder failed to start");
        return NULL;
    }
    jpeg_dec_io_t io = { .inbuf = jpg, .inbuf_len = (int)len };
    jpeg_dec_header_info_t info;
    const bool ok = jpeg_dec_parse_header(dec, &io, &info) == JPEG_ERR_OK && info.width && info.height;
    jpeg_dec_close(dec);
    if (!ok) {
        snprintf(err, err_size, "Not a JPEG the decoder can read");
        return NULL;
    }

    /* Cover the screen: the larger of the two ratios. The decoder scales down to 1/8 at
     * most, to sizes that are multiples of 8. */
    const double cover = dst_w / (double)info.width > dst_h / (double)info.height ? dst_w / (double)info.width
                                                                                   : dst_h / (double)info.height;
    if (cover < 1.0) {
        const double s = cover < 0.125 ? 0.125 : cover;
        cfg.scale.width = (uint16_t)round8(info.width * s);
        cfg.scale.height = (uint16_t)round8(info.height * s);
        if (cfg.scale.width > info.width || cfg.scale.height > info.height) {
            cfg.scale.width = cfg.scale.height = 0;
        }
    }

    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) {
        snprintf(err, err_size, "Decoder failed to start");
        return NULL;
    }
    uint16_t *out = NULL;
    io = (jpeg_dec_io_t){ .inbuf = jpg, .inbuf_len = (int)len };
    int out_len = 0;
    if (jpeg_dec_parse_header(dec, &io, &info) != JPEG_ERR_OK || jpeg_dec_get_outbuf_len(dec, &out_len) != JPEG_ERR_OK ||
        out_len <= 0) {
        snprintf(err, err_size, "Not a JPEG the decoder can read");
    } else if (out_len > DECODED_MAX) {
        snprintf(err, err_size, "Image too large (%ux%u)", (unsigned)info.width, (unsigned)info.height);
    } else if (!(out = heap_caps_aligned_calloc(16, 1, (size_t)out_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))) {
        snprintf(err, err_size, "Out of memory");
    } else {
        io.outbuf = (uint8_t *)out;
        if (jpeg_dec_process(dec, &io) != JPEG_ERR_OK) {
            snprintf(err, err_size, "Decoding failed");
            free(out);
            out = NULL;
        } else {
            *w = cfg.scale.width ? cfg.scale.width : info.width;
            *h = cfg.scale.height ? cfg.scale.height : info.height;
        }
    }
    jpeg_dec_close(dec);
    return out;
}

/* Crop src to the aspect of dst, centred, and resample it bilinearly to dst_w x dst_h. */
static void cover_resample(const uint16_t *src, int sw, int sh, uint16_t *dst, int dw, int dh)
{
    /* The part of the source that maps onto the destination, in 16.16 fixed point. */
    const double scale = sw / (double)dw < sh / (double)dh ? sw / (double)dw : sh / (double)dh;
    const double x0 = (sw - dw * scale) / 2.0, y0 = (sh - dh * scale) / 2.0;
    const int32_t step = (int32_t)(scale * 65536.0);
    int32_t fy = (int32_t)((y0 + scale / 2.0 - 0.5) * 65536.0);
    for (int y = 0; y < dh; y++, fy += step) {
        int yi = fy < 0 ? 0 : fy >> 16;
        const uint32_t wy = fy < 0 ? 0 : (fy >> 8) & 0xFF;
        if (yi >= sh - 1) {
            yi = sh - 2 < 0 ? 0 : sh - 2;
        }
        const uint16_t *r0 = src + (size_t)yi * sw, *r1 = sh > 1 ? r0 + sw : r0;
        int32_t fx = (int32_t)((x0 + scale / 2.0 - 0.5) * 65536.0);
        uint16_t *out = dst + (size_t)y * dw;
        for (int x = 0; x < dw; x++, fx += step) {
            int xi = fx < 0 ? 0 : fx >> 16;
            const uint32_t wx = fx < 0 ? 0 : (fx >> 8) & 0xFF;
            if (xi >= sw - 1) {
                xi = sw - 2 < 0 ? 0 : sw - 2;
            }
            const int xj = sw > 1 ? xi + 1 : xi;
            const uint16_t p[4] = { r0[xi], r0[xj], r1[xi], r1[xj] };
            const uint32_t w4[4] = { (256 - wx) * (256 - wy), wx * (256 - wy), (256 - wx) * wy, wx * wy };
            uint32_t r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; k++) {
                r += ((p[k] >> 11) & 0x1F) * w4[k];
                g += ((p[k] >> 5) & 0x3F) * w4[k];
                b += (p[k] & 0x1F) * w4[k];
            }
            out[x] = (uint16_t)(((r >> 16) << 11) | ((g >> 16) << 5) | (b >> 16));
        }
    }
}

bool backgrounds_load(const char *name, uint16_t *px, int w, int h, char *err, size_t err_size)
{
    char path[sizeof(BACKGROUNDS_DIR) + NAME_MAX_LEN + 2];
    if (!name || !name[0] || strchr(name, '/') || strlen(name) >= NAME_MAX_LEN) {
        snprintf(err, err_size, "Bad file name");
        return false;
    }
    if (!sdcard_mounted() && sdcard_mount() != ESP_OK) {
        snprintf(err, err_size, "No uSD card");
        return false;
    }
    snprintf(path, sizeof(path), BACKGROUNDS_DIR "/%s", name);
    size_t len = 0;
    uint8_t *jpg = read_file(path, &len, err, err_size);
    if (!jpg) {
        return false;
    }
    int sw = 0, sh = 0;
    uint16_t *img = decode(jpg, len, &sw, &sh, w, h, err, err_size);
    free(jpg);
    if (!img) {
        ESP_LOGW(TAG, "%s: %s", name, err);
        return false;
    }
    cover_resample(img, sw, sh, px, w, h);
    free(img);
    ESP_LOGI(TAG, "%s: decoded %dx%d, shown at %dx%d", name, sw, sh, w, h);
    return true;
}
