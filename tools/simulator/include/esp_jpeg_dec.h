#pragma once
/*
 * Simulator stand-in for espressif/esp_new_jpeg (same names and calls the device uses).
 * Implemented in src/jpeg_sim.c with libjpeg. Only the parts used by components/spotify.
 */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    JPEG_PIXEL_FORMAT_RGB888,
    JPEG_PIXEL_FORMAT_RGB565_BE,
    JPEG_PIXEL_FORMAT_RGB565_LE,
} jpeg_pixel_format_t;

typedef enum {
    JPEG_ERR_OK = 0,
    JPEG_ERR_FAIL = -1,
} jpeg_error_t;

typedef struct {
    uint16_t width;
    uint16_t height;
} jpeg_resolution_t;

typedef struct {
    jpeg_pixel_format_t output_type;
    jpeg_resolution_t scale;
    jpeg_resolution_t clipper;
} jpeg_dec_config_t;

#define DEFAULT_JPEG_DEC_CONFIG() {             \
    .output_type = JPEG_PIXEL_FORMAT_RGB888,    \
    .scale = {.width = 0, .height = 0},         \
    .clipper = {.width = 0, .height = 0},       \
}

typedef struct {
    uint8_t *inbuf;
    int      inbuf_len;
    int      inbuf_remain;
    uint8_t *outbuf;
    int      out_size;
} jpeg_dec_io_t;

typedef struct {
    uint16_t width;
    uint16_t height;
} jpeg_dec_header_info_t;

typedef struct jpeg_dec_s *jpeg_dec_handle_t;

jpeg_error_t jpeg_dec_open(jpeg_dec_config_t *config, jpeg_dec_handle_t *jpeg_dec);
jpeg_error_t jpeg_dec_parse_header(jpeg_dec_handle_t jpeg_dec, jpeg_dec_io_t *io, jpeg_dec_header_info_t *out_info);
jpeg_error_t jpeg_dec_get_outbuf_len(jpeg_dec_handle_t jpeg_dec, int *outbuf_len);
jpeg_error_t jpeg_dec_process(jpeg_dec_handle_t jpeg_dec, jpeg_dec_io_t *io);
jpeg_error_t jpeg_dec_close(jpeg_dec_handle_t jpeg_dec);

#ifdef __cplusplus
}
#endif
