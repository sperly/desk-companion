/*
 * Updating the ESP32-C6's firmware from the P4 (requirement N-3).
 *
 * The image is read into PSRAM first, then, with Wi-Fi stopped, streamed to the C6 over ESP-Hosted's OTA requests (begin, write, end,
 * activate); the C6 writes it to its spare app slot and only switches to it once it is
 * complete and checks out, so a failed or interrupted transfer leaves the running firmware
 * as it was. After activate the C6 restarts into the new firmware, and so does the P4, so
 * the two meet again from a clean start.
 *
 * The image is the C6 app (.bin, not the merged factory image), from an http(s):// URL or
 * a file (on the uSD card, /sdcard/...).
 */
#include "net.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/param.h>
#include <string.h>
#include <strings.h>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_hosted.h"
#include "esp_heap_caps.h"
#include "esp_hosted_ota.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "c6_ota";

#define CHUNK 1024      /* per OTA write request: ESP-Hosted 3.x takes at most ~1480 bytes in one */
#define MAX_IMAGE (0x1C0000)    /* a C6 app slot in ESP-Hosted's 4 MB layout */

/* Where the image comes from: an HTTP response or a file. */
typedef struct {
    esp_http_client_handle_t http;
    FILE *file;
    int64_t size;       /* -1 if the server did not say */
} source_t;

static esp_err_t source_open(source_t *s, const char *where)
{
    memset(s, 0, sizeof(*s));
    if (strncasecmp(where, "http://", 7) == 0 || strncasecmp(where, "https://", 8) == 0) {
        const esp_http_client_config_t cfg = {
            .url = where,
            .timeout_ms = 15000,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .buffer_size = 2048,
        };
        s->http = esp_http_client_init(&cfg);
        ESP_RETURN_ON_FALSE(s->http, ESP_ERR_NO_MEM, TAG, "HTTP client");
        esp_err_t err = esp_http_client_open(s->http, 0);
        if (err == ESP_OK) {
            s->size = esp_http_client_fetch_headers(s->http);
            const int status = esp_http_client_get_status_code(s->http);
            if (status != 200) {
                ESP_LOGE(TAG, "%s: HTTP %d", where, status);
                err = ESP_ERR_NOT_FOUND;
            }
        }
        if (err != ESP_OK) {
            esp_http_client_cleanup(s->http);
            s->http = NULL;
        }
        return err;
    }
    s->file = fopen(where, "rb");
    ESP_RETURN_ON_FALSE(s->file, ESP_ERR_NOT_FOUND, TAG, "cannot open %s", where);
    fseek(s->file, 0, SEEK_END);
    s->size = ftell(s->file);
    fseek(s->file, 0, SEEK_SET);
    return ESP_OK;
}

/* Fills buf as far as the source allows; returns the bytes read, 0 at the end, -1 on error. */
static int source_read(source_t *s, uint8_t *buf, int len)
{
    if (s->file) {
        const size_t n = fread(buf, 1, len, s->file);
        return ferror(s->file) ? -1 : (int)n;
    }
    int got = 0;
    while (got < len) {
        const int n = esp_http_client_read(s->http, (char *)buf + got, len - got);
        if (n < 0) {
            return -1;
        }
        if (n == 0) {
            break;
        }
        got += n;
    }
    return got;
}

static void source_close(source_t *s)
{
    if (s->file) {
        fclose(s->file);
    }
    if (s->http) {
        esp_http_client_close(s->http);
        esp_http_client_cleanup(s->http);
    }
}

/* Refuses anything that is not an app image for the C6, before the C6 is asked to take it. */
static esp_err_t check_header(const uint8_t *b, int len)
{
    const esp_image_header_t *h = (const esp_image_header_t *)b;
    ESP_RETURN_ON_FALSE(len >= (int)(sizeof(*h) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t)),
                        ESP_ERR_INVALID_SIZE, TAG, "image too short");
    ESP_RETURN_ON_FALSE(h->magic == ESP_IMAGE_HEADER_MAGIC, ESP_ERR_INVALID_ARG, TAG,
                        "not an app image (a merged/factory image will not do: use the app .bin)");
    ESP_RETURN_ON_FALSE(h->chip_id == ESP_CHIP_ID_ESP32C6, ESP_ERR_INVALID_ARG, TAG,
                        "image is for chip id %d, not the ESP32-C6", (int)h->chip_id);
    const esp_app_desc_t *d = (const esp_app_desc_t *)(b + sizeof(*h) + sizeof(esp_image_segment_header_t));
    if (d->magic_word == ESP_APP_DESC_MAGIC_WORD) {
        ESP_LOGI(TAG, "Image: %.32s %.32s (ESP-IDF %.32s)", d->project_name, d->version, d->idf_ver);
    }
    return ESP_OK;
}

/* The whole image, read before the C6 is touched (see net_cp_update). */
static esp_err_t load_image(const char *where, uint8_t **out, size_t *out_len)
{
    source_t src;
    ESP_RETURN_ON_ERROR(source_open(&src, where), TAG, "open %s", where);
    esp_err_t err = ESP_OK;
    size_t cap = src.size > 0 ? (size_t)src.size : MAX_IMAGE, len = 0;
    uint8_t *img = NULL;
    if (cap > MAX_IMAGE) {
        ESP_LOGE(TAG, "%lld bytes is more than a C6 app slot", (long long)src.size);
        err = ESP_ERR_INVALID_SIZE;
    } else if (!(img = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM))) {
        err = ESP_ERR_NO_MEM;
    }
    while (err == ESP_OK) {
        const int n = source_read(&src, img + len, (int)MIN(cap - len, 16384));
        if (n < 0) {
            ESP_LOGE(TAG, "Reading the image failed after %u bytes", (unsigned)len);
            err = ESP_FAIL;
        } else if (n == 0 || (len += n) == cap) {
            break;
        }
    }
    source_close(&src);
    if (err == ESP_OK && src.size > 0 && len != (size_t)src.size) {
        ESP_LOGE(TAG, "Got %u of %lld bytes", (unsigned)len, (long long)src.size);
        err = ESP_ERR_INVALID_SIZE;
    }
    if (err == ESP_OK) {
        err = check_header(img, (int)len);
    }
    if (err != ESP_OK) {
        free(img);
        return err;
    }
    *out = img;
    *out_len = len;
    return ESP_OK;
}

/* Streams the image to the C6; returns how it went. The C6 boots the old firmware unless
 * all of it arrived and end succeeded. */
static esp_err_t send_image(const uint8_t *img, size_t len)
{
    esp_err_t err = esp_hosted_slave_ota_begin();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "The C6 did not start the update: %s", esp_err_to_name(err));
        return err;
    }
    int last_pct = -10;
    size_t sent = 0;
    while (sent < len) {
        const size_t n = MIN(len - sent, CHUNK);
        err = esp_hosted_slave_ota_write(img + sent, n);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Write at %u failed: %s", (unsigned)sent, esp_err_to_name(err));
            break;
        }
        sent += n;
        const int pct = (int)(sent * 100 / len);
        if (pct >= last_pct + 10) {
            ESP_LOGI(TAG, "%3d %%", pct);
            last_pct = pct;
        }
    }
    /* Also after a failure: it closes the C6's half-written slot, which it never boots. */
    const esp_err_t end = esp_hosted_slave_ota_end();
    if (err != ESP_OK) {
        return err;
    }
    if (end != ESP_OK) {
        ESP_LOGE(TAG, "The C6 did not accept the image: %s", esp_err_to_name(end));
        return end;
    }
    /* 2.x firmware restarts into the new image before it answers, so no answer is no
     * failure here: the image was accepted, and the restart that follows shows which
     * firmware runs. */
    if (esp_hosted_slave_ota_activate() != ESP_OK) {
        ESP_LOGW(TAG, "The C6 did not confirm the switch (old firmware restarts before it answers)");
    }
    return ESP_OK;
}

esp_err_t net_cp_update(const char *where)
{
    ESP_RETURN_ON_FALSE(where && *where, ESP_ERR_INVALID_ARG, TAG, "no image given");
    net_status_t st;
    net_get_status(&st);
    ESP_RETURN_ON_FALSE(st.started, ESP_ERR_INVALID_STATE, TAG, "the C6 link is not up");

    uint8_t *img;
    size_t len;
    ESP_RETURN_ON_ERROR(load_image(where, &img, &len), TAG, "image");

    /* Wi-Fi off first, so only the update's own requests and answers cross the link: with
     * the 2.x firmware, other traffic made it stall and ESP-Hosted reset the P4 halfway. */
    ESP_LOGW(TAG, "Updating the C6 (%u bytes); Wi-Fi and Bluetooth stop until it restarts", (unsigned)len);
    esp_wifi_disconnect();
    esp_wifi_stop();
    vTaskDelay(pdMS_TO_TICKS(1000));

    const esp_err_t err = send_image(img, len);
    free(img);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Update abandoned; the C6 keeps its current firmware");
        esp_wifi_start();
        return err;
    }
    ESP_LOGW(TAG, "%u bytes sent and activated; the C6 restarts into it, and the P4 follows", (unsigned)len);
    esp_hosted_deinit();
    /* Long enough for the C6 to restart and start the new firmware: resetting it while that
     * firmware has not yet confirmed itself would make its bootloader go back to the old one. */
    vTaskDelay(pdMS_TO_TICKS(2000));
    esp_restart();
    return ESP_OK;
}
