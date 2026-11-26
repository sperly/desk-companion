/*
 * web.h on libcurl: HTTP and HTTPS requests with redirects, the same contract as the
 * ESP-IDF build (ESP_OK whenever a response arrived, the status is in resp->status).
 */
#include <curl/curl.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "web.h"

typedef struct {
    char *buf;
    size_t len;
    size_t max;
    int overflow;
} sink_t;

static size_t on_data(char *p, size_t size, size_t n, void *ud)
{
    sink_t *s = ud;
    const size_t add = size * n;
    if (s->len + add > s->max) {
        s->overflow = 1;
        return 0;
    }
    char *grown = realloc(s->buf, s->len + add + 1);
    if (!grown) {
        return 0;
    }
    s->buf = grown;
    memcpy(s->buf + s->len, p, add);
    s->len += add;
    s->buf[s->len] = '\0';
    return add;
}

esp_err_t web_request(const web_request_t *req, web_response_t *resp)
{
    if (!req || !req->url || !resp) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(resp, 0, sizeof(*resp));

    CURL *c = curl_easy_init();
    if (!c) {
        return ESP_ERR_NO_MEM;
    }
    sink_t sink = { .max = req->max_bytes ? req->max_bytes : 256 * 1024 };
    struct curl_slist *hdrs = NULL;
    for (size_t i = 0; i < req->header_count; i++) {
        char line[512];
        snprintf(line, sizeof(line), "%s: %s", req->headers[i].name, req->headers[i].value);
        hdrs = curl_slist_append(hdrs, line);
    }

    const char *method = req->method ? req->method : "GET";
    curl_easy_setopt(c, CURLOPT_URL, req->url);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, (long)(req->timeout_ms ? req->timeout_ms : 10000));
    curl_easy_setopt(c, CURLOPT_USERAGENT, "DeskCompanion/1.0");
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    if (hdrs) {
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
    }
    if (strcasecmp(method, "POST") == 0) {
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)(req->body_len ? req->body_len : (req->body ? strlen(req->body) : 0)));
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, req->body ? req->body : "");
    } else if (strcasecmp(method, "GET") != 0) {
        /* PUT and friends: an empty body, so Content-Length: 0 is sent as on the device */
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)(req->body_len ? req->body_len : (req->body ? strlen(req->body) : 0)));
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, req->body ? req->body : "");
    }

    const CURLcode rc = curl_easy_perform(c);
    long status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(c);

    if (sink.overflow) {
        free(sink.buf);
        return ESP_ERR_INVALID_SIZE;
    }
    if (rc != CURLE_OK) {
        fprintf(stderr, "web: %s: %s\n", req->url, curl_easy_strerror(rc));
        free(sink.buf);
        return ESP_FAIL;
    }
    resp->status = (int)status;
    resp->body = sink.buf ? sink.buf : strdup("");
    resp->len = sink.len;
    return ESP_OK;
}

esp_err_t web_get(const char *url, web_response_t *resp)
{
    web_request_t req = { .method = "GET", .url = url };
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
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        const bool safe = isalnum(*p) || *p == '-' || *p == '.' || *p == '_' || *p == '~';
        if (safe) {
            if (n + 1 < out_len) out[n] = (char)*p;
            n++;
        } else {
            if (n + 3 < out_len) snprintf(out + n, 4, "%%%02X", *p);
            n += 3;
        }
    }
    if (out_len) {
        out[n < out_len ? n : out_len - 1] = '\0';
    }
    return n;
}

/* Offset in seconds from "+hh:mm", "+hhmm", "Z", "GMT", "UTC" (empty = 0). */
static long zone_offset(const char *z)
{
    while (*z == ' ') z++;
    if (*z == '\0' || *z == 'Z' || strncasecmp(z, "GMT", 3) == 0 || strncasecmp(z, "UTC", 3) == 0) {
        return 0;
    }
    if (*z != '+' && *z != '-') {
        return 0;
    }
    const int sign = *z == '-' ? -1 : 1;
    int hh = 0, mm = 0;
    if (sscanf(z + 1, "%2d:%2d", &hh, &mm) < 1 && sscanf(z + 1, "%2d%2d", &hh, &mm) < 1) {
        return 0;
    }
    return sign * (hh * 3600L + mm * 60L);
}

time_t web_parse_date(const char *s)
{
    if (!s) {
        return 0;
    }
    struct tm tm = { 0 };
    const char *rest = NULL;
    /* RFC 822: "Thu, 26 Nov 2026 08:15:00 +0100" */
    rest = strptime(s, "%a, %d %b %Y %H:%M:%S", &tm);
    if (!rest) {
        /* ISO 8601: "2026-11-26T08:15:00Z", optional fraction and zone */
        memset(&tm, 0, sizeof(tm));
        rest = strptime(s, "%Y-%m-%dT%H:%M:%S", &tm);
        if (!rest) {
            return 0;
        }
        if (*rest == '.') {
            rest++;
            while (isdigit((unsigned char)*rest)) rest++;
        }
    }
    return timegm(&tm) - zone_offset(rest);
}
