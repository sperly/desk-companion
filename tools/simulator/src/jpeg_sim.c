/*
 * JPEG decoder for the simulator, same API as espressif/esp_new_jpeg (see
 * include/esp_jpeg_dec.h). Uses libjpeg; output is RGB565 little-endian like the device.
 */
#include <setjmp.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>

#include <jpeglib.h>

#include "esp_jpeg_dec.h"

struct jpeg_dec_s {
    jpeg_dec_config_t cfg;
    struct jpeg_decompress_struct cinfo;
    struct jpeg_error_mgr err;
    jmp_buf jb;
    const uint8_t *in;
    unsigned long in_len;
    int header_ok;
};

static void on_error(j_common_ptr c)
{
    struct jpeg_dec_s *d = (struct jpeg_dec_s *)((char *)c->err - offsetof(struct jpeg_dec_s, err));
    longjmp(d->jb, 1);
}

static void silence(j_common_ptr c, int level)
{
    (void)c;
    (void)level;
}

jpeg_error_t jpeg_dec_open(jpeg_dec_config_t *config, jpeg_dec_handle_t *jpeg_dec)
{
    struct jpeg_dec_s *d = calloc(1, sizeof(*d));
    if (!d) {
        return JPEG_ERR_FAIL;
    }
    d->cfg = *config;
    d->cinfo.err = jpeg_std_error(&d->err);
    d->err.error_exit = on_error;
    d->err.emit_message = silence;
    *jpeg_dec = d;
    return JPEG_ERR_OK;
}

jpeg_error_t jpeg_dec_parse_header(jpeg_dec_handle_t d, jpeg_dec_io_t *io, jpeg_dec_header_info_t *out_info)
{
    d->in = io->inbuf;
    d->in_len = (unsigned long)io->inbuf_len;
    d->cinfo.err = jpeg_std_error(&d->err);
    d->err.error_exit = on_error;
    d->err.emit_message = silence;
    if (setjmp(d->jb)) {
        jpeg_destroy_decompress(&d->cinfo);
        d->header_ok = 0;
        return JPEG_ERR_FAIL;
    }
    jpeg_create_decompress(&d->cinfo);
    jpeg_mem_src(&d->cinfo, d->in, d->in_len);
    jpeg_read_header(&d->cinfo, TRUE);
    d->cinfo.out_color_space = JCS_RGB;
    out_info->width = (uint16_t)d->cinfo.image_width;
    out_info->height = (uint16_t)d->cinfo.image_height;
    d->header_ok = 1;
    return JPEG_ERR_OK;
}

/* Output size: the configured scale (the device's decoder scales down), else the image's. */
static void out_size(jpeg_dec_handle_t d, unsigned *w, unsigned *h)
{
    *w = d->cfg.scale.width ? d->cfg.scale.width : d->cinfo.image_width;
    *h = d->cfg.scale.height ? d->cfg.scale.height : d->cinfo.image_height;
}

jpeg_error_t jpeg_dec_get_outbuf_len(jpeg_dec_handle_t d, int *outbuf_len)
{
    if (!d->header_ok) {
        return JPEG_ERR_FAIL;
    }
    const int bpp = d->cfg.output_type == JPEG_PIXEL_FORMAT_RGB888 ? 3 : 2;
    unsigned w, h;
    out_size(d, &w, &h);
    *outbuf_len = (int)w * (int)h * bpp;
    return JPEG_ERR_OK;
}

static uint8_t *put_px(uint8_t *out, jpeg_pixel_format_t type, unsigned r, unsigned g, unsigned b)
{
    const uint16_t px = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    if (type == JPEG_PIXEL_FORMAT_RGB565_BE) {
        *out++ = px >> 8;
        *out++ = px & 0xFF;
    } else if (type == JPEG_PIXEL_FORMAT_RGB565_LE) {
        *out++ = px & 0xFF;
        *out++ = px >> 8;
    } else {
        *out++ = (uint8_t)r;
        *out++ = (uint8_t)g;
        *out++ = (uint8_t)b;
    }
    return out;
}

jpeg_error_t jpeg_dec_process(jpeg_dec_handle_t d, jpeg_dec_io_t *io)
{
    if (!d->header_ok) {
        return JPEG_ERR_FAIL;
    }
    if (setjmp(d->jb)) {
        jpeg_abort_decompress(&d->cinfo);
        return JPEG_ERR_FAIL;
    }
    jpeg_start_decompress(&d->cinfo);
    const unsigned w = d->cinfo.output_width, h = d->cinfo.output_height;
    unsigned ow, oh;
    out_size(d, &ow, &oh);
    unsigned char *row = malloc((size_t)w * d->cinfo.output_components);
    if (!row) {
        jpeg_abort_decompress(&d->cinfo);
        return JPEG_ERR_FAIL;
    }
    /* Nearest neighbour: output row oy comes from source row oy * h / oh. */
    uint8_t *out = io->outbuf;
    unsigned oy = 0;
    while (d->cinfo.output_scanline < h) {
        const unsigned sy = d->cinfo.output_scanline;
        JSAMPROW rp = row;
        jpeg_read_scanlines(&d->cinfo, &rp, 1);
        for (; oy < oh && (unsigned long)oy * h / oh == sy; oy++) {
            for (unsigned ox = 0; ox < ow; ox++) {
                const unsigned x = (unsigned)((unsigned long)ox * w / ow);
                out = put_px(out, d->cfg.output_type, row[x * 3], row[x * 3 + 1], row[x * 3 + 2]);
            }
        }
    }
    free(row);
    jpeg_finish_decompress(&d->cinfo);
    io->out_size = (int)(out - io->outbuf);
    return JPEG_ERR_OK;
}

jpeg_error_t jpeg_dec_close(jpeg_dec_handle_t d)
{
    if (d) {
        if (d->header_ok) {
            jpeg_destroy_decompress(&d->cinfo);
        }
        free(d);
    }
    return JPEG_ERR_OK;
}
