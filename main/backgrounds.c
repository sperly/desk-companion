/*
 * Background images: JPEG, PNG, BMP and GIF files in BACKGROUNDS_DIR. The format is told by
 * the file's first bytes, not its name.
 *
 * JPEG is decoded with esp_new_jpeg (the simulator has a stand-in with the same calls),
 * which scales large photos down itself to about the size that covers the screen, so a
 * 12-megapixel photo never has to fit in memory at full size. It cannot read progressive
 * JPEGs; those go to stb_image like the formats below, with the same limit.
 *
 * PNG, BMP and GIF (the first frame only) are decoded with stb_image at full size, so they
 * are limited to as many pixels as the screen has (OTHER_MAX_PIXELS); a larger one is
 * refused before decoding. Transparent parts are not blended with anything.
 *
 * Either way the result is then cropped to the screen's aspect and resampled (bilinear) to
 * the exact size.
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
#include "stb_image.h"

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#endif

static const char *TAG = "backgrounds";

#define NAME_MAX_LEN 64
#define FILE_MAX     (16 * 1024 * 1024)      /* a file larger than this is refused */  
#define DECODED_MAX  (12 * 1024 * 1024)      /* RGB565 bytes after the decoder's scaling */
#define OTHER_MAX_W  1920                    /* PNG, BMP and GIF: at most this many pixels */
#define OTHER_MAX_H  480
#define OTHER_MAX_PIXELS ((long)OTHER_MAX_W * OTHER_MAX_H)
#define DECODE_STACK (32 * 1024)             /* stb_image's PNG inflater keeps ~7 KB on the stack */

typedef enum { FMT_UNKNOWN, FMT_JPEG, FMT_PNG, FMT_BMP, FMT_GIF } img_format_t;

/* Whether a JPEG's frame header is progressive (SOF2), which esp_new_jpeg does not read. */
static bool jpeg_progressive(const uint8_t *d, size_t len)
{
    size_t i = 2;
    while (i + 4 <= len && d[i] == 0xFF) {
        const uint8_t m = d[i + 1];
        if (m == 0xFF) {        /* fill byte */
            i++;
            continue;
        }
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            return m == 0xC2;
        }
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {     /* no length */
            i += 2;
            continue;
        }
        i += 2 + (((size_t)d[i + 2] << 8) | d[i + 3]);
    }
    return false;
}

static img_format_t sniff(const uint8_t *d, size_t len)
{
    if (len >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) {
        return FMT_JPEG;
    }
    if (len >= 8 && memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0) {
        return FMT_PNG;
    }
    if (len >= 6 && (memcmp(d, "GIF87a", 6) == 0 || memcmp(d, "GIF89a", 6) == 0)) {
        return FMT_GIF;
    }
    if (len >= 2 && d[0] == 'B' && d[1] == 'M') {
        return FMT_BMP;
    }
    return FMT_UNKNOWN;
}

static bool is_image(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || name[0] == '.' || strpbrk(name, ";=")) {     /* ; and = separate ui.backgrounds */
        return false;
    }
    char ext[6] = "";
    for (int i = 0; i < 5 && dot[i + 1]; i++) {
        ext[i] = (char)tolower((unsigned char)dot[i + 1]);
    }
    return strcmp(ext, "jpg") == 0 || strcmp(ext, "jpeg") == 0 || strcmp(ext, "png") == 0 || strcmp(ext, "bmp") == 0 ||
           strcmp(ext, "gif") == 0;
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
        if (e->d_type != DT_DIR && is_image(e->d_name) && strlen(e->d_name) < NAME_MAX_LEN) {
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

/* Decode a JPEG, scaled by the decoder to at least dst_w x dst_h where it is larger. */
static uint16_t *decode_jpeg(uint8_t *jpg, size_t len, int *w, int *h, int dst_w, int dst_h, char *err,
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

/* PNG, BMP or GIF with stb_image, at full size, to RGB565. */
typedef struct {
    const uint8_t *data;
    size_t len;
    uint16_t *out;
    int w, h;
    char *err;
    size_t err_size;
#ifdef ESP_PLATFORM
    SemaphoreHandle_t done;
#endif
} other_job_t;

static void decode_other_run(other_job_t *j)
{
    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory(j->data, (int)j->len, &w, &h, &comp) || w <= 0 || h <= 0) {
        snprintf(j->err, j->err_size, "Not an image the decoder can read");
        return;
    }
    if ((long)w * h > OTHER_MAX_PIXELS) {
        snprintf(j->err, j->err_size, "%dx%d is too large, at most %dx%d", w, h, OTHER_MAX_W, OTHER_MAX_H);
        return;
    }
    uint8_t *rgb = stbi_load_from_memory(j->data, (int)j->len, &w, &h, &comp, 3);
    if (!rgb) {
        const char *why = stbi_failure_reason();
        snprintf(j->err, j->err_size, why && strcmp(why, "outofmem") == 0 ? "Out of memory" : "Decoding failed");
        return;
    }
    /* RGB888 to RGB565 in place: each pixel is written at 2 * i, behind where it is read. */
    uint16_t *px = (uint16_t *)rgb;
    const size_t n = (size_t)w * h;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *p = rgb + i * 3;
        px[i] = (uint16_t)(((p[0] & 0xF8) << 8) | ((p[1] & 0xFC) << 3) | (p[2] >> 3));
    }
    j->out = px;
    j->w = w;
    j->h = h;
}

#ifdef ESP_PLATFORM
static void decode_other_task(void *arg)
{
    other_job_t *j = arg;
    decode_other_run(j);
    xSemaphoreGive(j->done);
    vTaskDeleteWithCaps(NULL);
}
#endif

/* Runs in a task of its own on the device: the caller may be a task with a small stack
 * (the console's, or a settings listener's). */
static uint16_t *decode_other(const uint8_t *data, size_t len, int *w, int *h, char *err, size_t err_size)
{
    other_job_t j = { .data = data, .len = len, .err = err, .err_size = err_size };
#ifdef ESP_PLATFORM
    j.done = xSemaphoreCreateBinary();
    if (!j.done || xTaskCreatePinnedToCoreWithCaps(decode_other_task, "bg_decode", DECODE_STACK, &j,
                                                   uxTaskPriorityGet(NULL), NULL, tskNO_AFFINITY,
                                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        snprintf(err, err_size, "Out of memory");
        if (j.done) {
            vSemaphoreDelete(j.done);
        }
        return NULL;
    }
    xSemaphoreTake(j.done, portMAX_DELAY);
    vSemaphoreDelete(j.done);
#else
    decode_other_run(&j);
#endif
    *w = j.w;
    *h = j.h;
    return j.out;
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
    uint8_t *data = read_file(path, &len, err, err_size);
    if (!data) {
        return false;
    }
    int sw = 0, sh = 0;
    uint16_t *img = NULL;
    switch (sniff(data, len)) {
    case FMT_JPEG:
        if (jpeg_progressive(data, len)) {
            img = decode_other(data, len, &sw, &sh, err, err_size);
            break;
        }
        img = decode_jpeg(data, len, &sw, &sh, w, h, err, err_size);
        if (!img && strcmp(err, "Out of memory") != 0) {
            /* Another kind it cannot read. Keep the first reason unless the second is the size. */
            char err2[72] = "";
            img = decode_other(data, len, &sw, &sh, err2, sizeof(err2));
            if (img || strstr(err2, "too large")) {
                snprintf(err, err_size, "%s", img ? "" : err2);
            }
        }
        break;
    case FMT_PNG:
    case FMT_BMP:
    case FMT_GIF:
        img = decode_other(data, len, &sw, &sh, err, err_size);
        break;
    default:
        snprintf(err, err_size, "Not a JPEG, PNG, BMP or GIF file");
        break;
    }
    free(data);
    if (!img) {
        ESP_LOGW(TAG, "%s: %s", name, err);
        return false;
    }
    cover_resample(img, sw, sh, px, w, h);
    free(img);
    ESP_LOGI(TAG, "%s: decoded %dx%d, shown at %dx%d", name, sw, sh, w, h);
    return true;
}
