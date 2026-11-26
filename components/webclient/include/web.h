#pragma once

#include <stddef.h>
#include <time.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    const char *value;
} web_header_t;

typedef struct {
    const char *method;             /* "GET" (default) or "POST" */
    const char *url;                /* http:// or https:// (certificates checked against the Mozilla bundle) */
    const web_header_t *headers;
    size_t header_count;
    const char *body;               /* POST body, optional */
    size_t body_len;                /* 0 = strlen(body) */
    int timeout_ms;                 /* 0 = 10000 */
    size_t max_bytes;               /* response size limit, 0 = 256 KiB */
} web_request_t;

typedef struct {
    int status;                     /* HTTP status code */
    char *body;                     /* NUL-terminated, allocated in PSRAM; free with web_response_free() */
    size_t len;
} web_response_t;

/**
 * @brief Perform one HTTP(S) request (follows redirects).
 *
 * Returns ESP_OK whenever an HTTP response was received, including 4xx/5xx:
 * check resp->status. Needs a working network and a correct clock for HTTPS.
 */
esp_err_t web_request(const web_request_t *req, web_response_t *resp);

/** GET shortcut. */
esp_err_t web_get(const char *url, web_response_t *resp);

void web_response_free(web_response_t *resp);

/** Percent-encode a string for use in a URL query. Returns the length written (without NUL). */
size_t web_url_encode(const char *in, char *out, size_t out_len);

/**
 * Parse an RFC 822 ("Thu, 26 Nov 2026 08:15:00 +0100") or ISO 8601
 * ("2026-11-26T08:15:00Z") date into UTC epoch seconds. Returns 0 on failure.
 */
time_t web_parse_date(const char *s);

#ifdef __cplusplus
}
#endif
