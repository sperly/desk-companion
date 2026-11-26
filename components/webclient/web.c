#include "web.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"

static const char *TAG = "web";

#define DEFAULT_TIMEOUT_MS 10000
#define DEFAULT_MAX_BYTES  (256 * 1024)

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
    size_t max;
    bool overflow;
} rx_t;

static esp_err_t http_event(esp_http_client_event_t *e)
{
    rx_t *rx = e->user_data;
    if (e->event_id != HTTP_EVENT_ON_DATA || !rx || e->data_len <= 0) {
        return ESP_OK;
    }
    /* Ignore bodies of redirect responses; the final response follows. */
    const int status = esp_http_client_get_status_code(e->client);
    if (status >= 300 && status < 400) {
        return ESP_OK;
    }
    if (rx->len + (size_t)e->data_len > rx->max) {
        rx->overflow = true;
        return ESP_FAIL;
    }
    if (rx->len + (size_t)e->data_len + 1 > rx->cap) {
        size_t cap = rx->cap ? rx->cap * 2 : 16 * 1024;
        while (cap < rx->len + (size_t)e->data_len + 1) {
            cap *= 2;
        }
        char *nb = heap_caps_realloc(rx->buf, cap, MALLOC_CAP_SPIRAM);
        if (!nb) {
            rx->overflow = true;
            return ESP_FAIL;
        }
        rx->buf = nb;
        rx->cap = cap;
    }
    memcpy(rx->buf + rx->len, e->data, e->data_len);
    rx->len += e->data_len;
    rx->buf[rx->len] = '\0';
    return ESP_OK;
}

esp_err_t web_request(const web_request_t *req, web_response_t *resp)
{
    if (!req || !req->url || !resp) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(resp, 0, sizeof(*resp));

    rx_t rx = { .max = req->max_bytes ? req->max_bytes : DEFAULT_MAX_BYTES };
    const char *m = req->method ? req->method : "GET";
    esp_http_client_method_t method;
    if (strcasecmp(m, "GET") == 0) {
        method = HTTP_METHOD_GET;
    } else if (strcasecmp(m, "POST") == 0) {
        method = HTTP_METHOD_POST;
    } else if (strcasecmp(m, "PUT") == 0) {
        method = HTTP_METHOD_PUT;
    } else {
        return ESP_ERR_INVALID_ARG;
    }
    const bool has_body = method != HTTP_METHOD_GET;
    const esp_http_client_config_t cfg = {
        .url = req->url,
        .method = method,
        .timeout_ms = req->timeout_ms ? req->timeout_ms : DEFAULT_TIMEOUT_MS,
        .event_handler = http_event,
        .user_data = &rx,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,
        .max_redirection_count = 5,
        .user_agent = "DeskCompanion/1.0",
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return ESP_ERR_NO_MEM;
    }
    for (size_t i = 0; i < req->header_count; i++) {
        esp_http_client_set_header(client, req->headers[i].name, req->headers[i].value);
    }
    if (has_body) {                     /* PUT/POST always send Content-Length, even when empty */
        const char *body = req->body ? req->body : "";
        const int len = req->body ? (req->body_len ? (int)req->body_len : (int)strlen(req->body)) : 0;
        esp_http_client_set_post_field(client, body, len);
    }

    esp_err_t err = esp_http_client_perform(client);
    resp->status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (rx.overflow) {
        ESP_LOGW(TAG, "response from %s exceeds %u bytes", req->url, (unsigned)rx.max);
        free(rx.buf);
        return ESP_ERR_INVALID_SIZE;
    }
    if (err != ESP_OK) {
        free(rx.buf);
        resp->status = 0;
        return err;
    }
    if (!rx.buf) {                      /* empty body */
        rx.buf = heap_caps_calloc(1, 1, MALLOC_CAP_SPIRAM);
    }
    resp->body = rx.buf;
    resp->len = rx.len;
    return resp->body ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t web_get(const char *url, web_response_t *resp)
{
    const web_request_t req = { .url = url };
    return web_request(&req, resp);
}

void web_response_free(web_response_t *resp)
{
    if (resp) {
        free(resp->body);
        resp->body = NULL;
        resp->len = 0;
    }
}

size_t web_url_encode(const char *in, char *out, size_t out_len)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    if (!out || !out_len) {
        return 0;
    }
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        const bool plain = isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~';
        if (n + (plain ? 1 : 3) + 1 > out_len) {
            break;
        }
        if (plain) {
            out[n++] = (char)*p;
        } else {
            out[n++] = '%';
            out[n++] = hex[*p >> 4];
            out[n++] = hex[*p & 0x0f];
        }
    }
    out[n] = '\0';
    return n;
}

/* ---------------------------------------------------------------- Dates --- */

static int64_t days_from_civil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

/* "+0100", "-05:00", "Z", "GMT" at the start of s -> offset in seconds east of UTC. */
static int zone_offset(const char *s)
{
    while (*s == ' ') {
        s++;
    }
    if (*s == '+' || *s == '-') {
        int sign = *s == '-' ? -1 : 1;
        int hh = 0, mm = 0;
        if (sscanf(s + 1, "%2d:%2d", &hh, &mm) < 2) {
            sscanf(s + 1, "%2d%2d", &hh, &mm);
        }
        return sign * (hh * 3600 + mm * 60);
    }
    return 0;
}

/* RFC 822 ("Thu, 26 Nov 2026 08:15:00 GMT") or ISO 8601 ("2026-11-26T08:15:00Z"). 0 on failure. */
time_t web_parse_date(const char *s)
{
    static const char *const months = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0, pos = 0;

    while (*s == ' ') {
        s++;
    }
    if (isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) && isdigit((unsigned char)s[2]) &&
        isdigit((unsigned char)s[3]) && s[4] == '-') {
        if (sscanf(s, "%d-%d-%dT%d:%d:%d%n", &y, &mo, &d, &h, &mi, &se, &pos) < 6) {
            return 0;
        }
        const char *z = s + pos;
        if (*z == '.') {                       /* fractional seconds */
            z++;
            while (isdigit((unsigned char)*z)) {
                z++;
            }
        }
        return (time_t)(days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se - zone_offset(z));
    }

    const char *comma = strchr(s, ',');
    if (comma) {
        s = comma + 1;
    }
    char mon[4] = { 0 };
    if (sscanf(s, "%d %3s %d %d:%d:%d%n", &d, mon, &y, &h, &mi, &se, &pos) < 6) {
        return 0;
    }
    const char *m = NULL;
    for (int i = 0; i < 12; i++) {
        if (strncasecmp(mon, months + 3 * i, 3) == 0) {
            m = months + 3 * i;
            mo = i + 1;
            break;
        }
    }
    if (!m) {
        return 0;
    }
    if (y < 100) {
        y += y < 70 ? 2000 : 1900;
    }
    return (time_t)(days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se - zone_offset(s + pos));
}

