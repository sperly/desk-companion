/*
 * Gmail unread list over IMAP (imap.gmail.com:993, TLS, app password).
 *
 * Per check: LOGIN, EXAMINE INBOX (read-only), UID SEARCH UNSEEN, then a
 * header-only FETCH of the newest unread messages. Nothing is ever marked as
 * read and message bodies are never downloaded.
 */

#include "mail.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "audio.h"
#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net.h"
#include "settings.h"
#include "web.h"

static const char *TAG = "mail";

#define IMAP_HOST       "imap.gmail.com"
#define IMAP_PORT       993
#define IO_TIMEOUT_MS   20000
#define MAX_RESPONSE    (256 * 1024)
#define RETRY_MIN_S     60
#define RETRY_MAX_S     900

static mail_data_t s_data;
static bool s_have_data;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;

/* New-mail detection: highest unread UID seen, per account. */
static char s_baseline_user[MAIL_USER_MAX];
static uint32_t s_max_uid;
static bool s_baseline_valid;

const char *mail_state_name(mail_state_t s)
{
    switch (s) {
    case MAIL_STATE_OK:             return "ok";
    case MAIL_STATE_NOT_CONFIGURED: return "not configured";
    case MAIL_STATE_AUTH_FAILED:    return "authentication failed";
    case MAIL_STATE_ERROR:          return "error";
    default:                        return "no data yet";
    }
}

/* ============================================================ IMAP client == */

typedef struct {
    esp_tls_t *tls;
    char      *buf;         /* last response, NUL-terminated */
    size_t     len;
    size_t     cap;
    int        tag_no;
    char       tag[16];
} imap_t;

typedef enum { IMAP_OK = 0, IMAP_NO, IMAP_BAD, IMAP_IO } imap_result_t;

static bool imap_write_all(imap_t *c, const char *data, size_t len)
{
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(IO_TIMEOUT_MS);
    while (len > 0) {
        const ssize_t n = esp_tls_conn_write(c->tls, data, len);
        if (n > 0) {
            data += n;
            len -= (size_t)n;
        } else if ((n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) &&
                   xTaskGetTickCount() < deadline) {
            vTaskDelay(pdMS_TO_TICKS(10));
        } else {
            return false;
        }
    }
    return true;
}

/* Does the buffer end with the tagged completion line of the current command? */
static bool response_complete(const imap_t *c, bool greeting)
{
    if (c->len < 2 || c->buf[c->len - 2] != '\r' || c->buf[c->len - 1] != '\n') {
        return false;
    }
    if (greeting) {
        return true;                        /* a single "* OK ..." line */
    }
    const char *line = c->buf;
    for (const char *p = c->buf + c->len - 3; p > c->buf; p--) {
        if (p[0] == '\r' && p[1] == '\n') {
            line = p + 2;
            break;
        }
    }
    const size_t tl = strlen(c->tag);
    return strncmp(line, c->tag, tl) == 0 && line[tl] == ' ';
}

static imap_result_t imap_read_response(imap_t *c, bool greeting)
{
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(IO_TIMEOUT_MS);
    c->len = 0;
    c->buf[0] = '\0';
    for (;;) {
        if (c->cap - c->len < 4096) {
            if (c->cap >= MAX_RESPONSE) {
                ESP_LOGW(TAG, "IMAP response too large");
                return IMAP_IO;
            }
            char *nb = heap_caps_realloc(c->buf, c->cap * 2, MALLOC_CAP_SPIRAM);
            if (!nb) {
                return IMAP_IO;
            }
            c->buf = nb;
            c->cap *= 2;
        }
        const ssize_t n = esp_tls_conn_read(c->tls, c->buf + c->len, c->cap - c->len - 1);
        if (n > 0) {
            c->len += (size_t)n;
            c->buf[c->len] = '\0';
            if (response_complete(c, greeting)) {
                break;
            }
        } else if ((n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) &&
                   xTaskGetTickCount() < deadline) {
            vTaskDelay(1);
            continue;
        } else {
            ESP_LOGW(TAG, "IMAP read failed (%d)", (int)n);
            return IMAP_IO;
        }
    }
    if (greeting) {
        return strncmp(c->buf, "* OK", 4) == 0 ? IMAP_OK : IMAP_BAD;
    }
    const char *line = c->buf + c->len - 2;
    while (line > c->buf && line[-1] != '\n') {
        line--;
    }
    const char *status = line + strlen(c->tag) + 1;
    if (strncmp(status, "OK", 2) == 0) {
        return IMAP_OK;
    }
    return strncmp(status, "NO", 2) == 0 ? IMAP_NO : IMAP_BAD;
}

/* Send "<tag> <command>" and read the response. Not logged: LOGIN contains the password. */
static imap_result_t imap_cmd(imap_t *c, const char *fmt, ...)
{
    char cmd[512];
    snprintf(c->tag, sizeof(c->tag), "D%d", ++c->tag_no);
    int n = snprintf(cmd, sizeof(cmd), "%s ", c->tag);
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(cmd + n, sizeof(cmd) - n, fmt, ap);
    va_end(ap);
    if (n <= 0 || (size_t)n + 3 > sizeof(cmd)) {
        return IMAP_IO;
    }
    cmd[n++] = '\r';
    cmd[n++] = '\n';
    if (!imap_write_all(c, cmd, (size_t)n)) {
        return IMAP_IO;
    }
    return imap_read_response(c, false);
}

/* Quote a string for an IMAP command. Returns false for characters that cannot be quoted. */
static bool imap_quote(const char *in, char *out, size_t out_size)
{
    size_t n = 0;
    out[n++] = '"';
    for (; *in; in++) {
        if ((unsigned char)*in < 0x20) {
            return false;
        }
        if ((*in == '"' || *in == '\\') && n + 2 < out_size) {
            out[n++] = '\\';
        }
        if (n + 2 >= out_size) {
            return false;
        }
        out[n++] = *in;
    }
    out[n++] = '"';
    out[n] = '\0';
    return true;
}

static void imap_close(imap_t *c)
{
    if (c->tls) {
        esp_tls_conn_destroy(c->tls);
    }
    free(c->buf);
    memset(c, 0, sizeof(*c));
}

static esp_err_t imap_open(imap_t *c)
{
    memset(c, 0, sizeof(*c));
    c->cap = 16 * 1024;
    c->buf = heap_caps_malloc(c->cap, MALLOC_CAP_SPIRAM);
    c->tls = esp_tls_init();
    if (!c->buf || !c->tls) {
        imap_close(c);
        return ESP_ERR_NO_MEM;
    }
    const esp_tls_cfg_t cfg = {
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = IO_TIMEOUT_MS,
    };
    if (esp_tls_conn_new_sync(IMAP_HOST, strlen(IMAP_HOST), IMAP_PORT, &cfg, c->tls) != 1) {
        ESP_LOGW(TAG, "cannot connect to %s:%d", IMAP_HOST, IMAP_PORT);
        imap_close(c);
        return ESP_ERR_NOT_FINISHED;
    }
    if (imap_read_response(c, true) != IMAP_OK) {
        ESP_LOGW(TAG, "no IMAP greeting");
        imap_close(c);
        return ESP_FAIL;
    }
    return ESP_OK;
}

/* ========================================================== Header decoding == */

static int b64_val(int ch)
{
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (ch == '+') return 62;
    if (ch == '/') return 63;
    return -1;
}

static size_t b64_decode(const char *in, size_t n, char *out, size_t out_size)
{
    size_t o = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        const int v = b64_val((unsigned char)in[i]);
        if (v < 0) {
            continue;               /* padding and whitespace */
        }
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o + 1 < out_size) {
                out[o++] = (char)((acc >> bits) & 0xff);
            }
        }
    }
    return o;
}

static int hex_val(int ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static size_t q_decode(const char *in, size_t n, char *out, size_t out_size)
{
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < out_size; i++) {
        if (in[i] == '_') {
            out[o++] = ' ';
        } else if (in[i] == '=' && i + 2 < n && hex_val(in[i + 1]) >= 0 && hex_val(in[i + 2]) >= 0) {
            out[o++] = (char)(hex_val(in[i + 1]) * 16 + hex_val(in[i + 2]));
            i += 2;
        } else {
            out[o++] = in[i];
        }
    }
    return o;
}

/* Append bytes to out. Latin-1 style charsets are converted to UTF-8. */
static void append_bytes(char *out, size_t *o, size_t out_size, const char *in, size_t n, bool latin1)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)in[i];
        if (ch < 0x20 || ch == 0x7f) {
            ch = ' ';
        }
        if (latin1 && ch >= 0x80) {
            if (*o + 3 >= out_size) return;
            out[(*o)++] = (char)(0xC0 | (ch >> 6));
            out[(*o)++] = (char)(0x80 | (ch & 0x3F));
        } else {
            if (*o + 2 >= out_size) return;
            out[(*o)++] = (char)ch;
        }
    }
}

/* Parse "=?charset?B|Q?text?=" at p. On success returns the length consumed. */
static size_t parse_encoded_word(const char *p, char *out, size_t out_size, size_t *o)
{
    if (p[0] != '=' || p[1] != '?') {
        return 0;
    }
    const char *cs = p + 2;
    const char *cs_end = strchr(cs, '?');
    if (!cs_end || cs_end[1] == '\0' || cs_end[2] != '?') {
        return 0;
    }
    const char enc = (char)toupper((unsigned char)cs_end[1]);
    const char *text = cs_end + 3;
    const char *text_end = strstr(text, "?=");
    if (!text_end || (enc != 'B' && enc != 'Q')) {
        return 0;
    }
    char tmp[256];
    const size_t n = (size_t)(text_end - text);
    const size_t dn = enc == 'B' ? b64_decode(text, n, tmp, sizeof(tmp)) : q_decode(text, n, tmp, sizeof(tmp));
    size_t cl = (size_t)(cs_end - cs);
    const char *star = memchr(cs, '*', cl);      /* RFC 2231 language suffix */
    if (star) {
        cl = (size_t)(star - cs);
    }
    const bool utf8 = (cl == 5 && strncasecmp(cs, "utf-8", 5) == 0) || (cl == 4 && strncasecmp(cs, "utf8", 4) == 0) ||
                      (cl == 8 && strncasecmp(cs, "us-ascii", 8) == 0);
    append_bytes(out, o, out_size, tmp, dn, !utf8);
    return (size_t)(text_end + 2 - p);
}

/* Decode a header value (RFC 2047 words, folded whitespace) into UTF-8. */
static void decode_header_value(const char *in, char *out, size_t out_size)
{
    size_t o = 0;
    bool prev_encoded = false;
    while (*in && o + 2 < out_size) {
        if (prev_encoded && isspace((unsigned char)*in)) {      /* whitespace between encoded words is dropped */
            const char *q = in;
            while (isspace((unsigned char)*q)) q++;
            if (q[0] == '=' && q[1] == '?') {
                in = q;
                continue;
            }
        }
        const size_t used = parse_encoded_word(in, out, out_size, &o);
        if (used) {
            in += used;
            prev_encoded = true;
            continue;
        }
        append_bytes(out, &o, out_size, in, 1, false);
        prev_encoded = false;
        in++;
    }
    while (o > 0 && out[o - 1] == ' ') {
        o--;
    }
    out[o] = '\0';
    /* trim leading spaces */
    size_t lead = 0;
    while (out[lead] == ' ') lead++;
    if (lead) {
        memmove(out, out + lead, o - lead + 1);
    }
}

/* Cut at max bytes on a UTF-8 boundary. */
static void utf8_trim(char *s, size_t max)
{
    if (strlen(s) <= max) {
        return;
    }
    size_t n = max;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) {
        n--;
    }
    s[n] = '\0';
}

/* '"Name" <a@b>' or 'Name <a@b>' or 'a@b' -> "Name" (or the address). */
static void format_from(const char *raw, char *out, size_t out_size)
{
    char name_raw[160];
    const char *lt = strrchr(raw, '<');
    const char *gt = lt ? strchr(lt, '>') : NULL;
    size_t nl = lt ? (size_t)(lt - raw) : strlen(raw);
    if (nl >= sizeof(name_raw)) {
        nl = sizeof(name_raw) - 1;
    }
    memcpy(name_raw, raw, nl);
    name_raw[nl] = '\0';

    char name[160];
    decode_header_value(name_raw, name, sizeof(name));
    size_t len = strlen(name);
    if (len >= 2 && name[0] == '"' && name[len - 1] == '"') {      /* strip quotes */
        memmove(name, name + 1, len - 2);
        name[len - 2] = '\0';
    }
    if (name[0]) {
        strlcpy(out, name, out_size);
    } else if (lt && gt) {
        snprintf(out, out_size, "%.*s", (int)(gt - lt - 1), lt + 1);
    } else {
        strlcpy(out, "?", out_size);
    }
    utf8_trim(out, MAIL_FROM_MAX - 1);
}

/* Parse a raw header block (From/Subject/Date) of n bytes into item. */
static void parse_headers(const char *hdr, size_t n, mail_item_t *it)
{
    char line[512];
    strlcpy(it->subject, "(no subject)", sizeof(it->subject));
    strlcpy(it->from, "?", sizeof(it->from));
    size_t i = 0;
    while (i < n) {
        size_t l = 0;
        /* One logical header line: CRLF followed by space or tab continues it. */
        while (i < n) {
            if (hdr[i] == '\r' && i + 1 < n && hdr[i + 1] == '\n') {
                if (i + 2 < n && (hdr[i + 2] == ' ' || hdr[i + 2] == '\t')) {
                    if (l + 1 < sizeof(line)) line[l++] = ' ';
                    i += 3;
                    continue;
                }
                i += 2;
                break;
            }
            if (l + 1 < sizeof(line)) line[l++] = hdr[i];
            i++;
        }
        line[l] = '\0';
        const char *val = strchr(line, ':');
        if (!val) {
            continue;
        }
        const size_t name_len = (size_t)(val - line);
        val++;
        while (*val == ' ' || *val == '\t') val++;
        if (name_len == 4 && strncasecmp(line, "From", 4) == 0) {
            format_from(val, it->from, sizeof(it->from));
        } else if (name_len == 7 && strncasecmp(line, "Subject", 7) == 0) {
            char subj[320];
            decode_header_value(val, subj, sizeof(subj));
            if (subj[0]) {
                utf8_trim(subj, MAIL_SUBJECT_MAX - 1);
                strlcpy(it->subject, subj, sizeof(it->subject));
            }
        } else if (name_len == 4 && strncasecmp(line, "Date", 4) == 0) {
            it->date = web_parse_date(val);
        }
    }
}

/* ========================================================== Response parsing == */

static bool contains(const char *s, size_t len, const char *needle)
{
    const size_t nl = strlen(needle);
    for (size_t i = 0; i + nl <= len; i++) {
        if (memcmp(s + i, needle, nl) == 0) {
            return true;
        }
    }
    return false;
}

/* Find "UID <number>" within [s, e). */
static uint32_t find_uid(const char *s, const char *e)
{
    for (; s + 4 < e; s++) {
        if (strncmp(s, "UID ", 4) == 0 && (s[-1] == ' ' || s[-1] == '(')) {
            return (uint32_t)strtoul(s + 4, NULL, 10);
        }
    }
    return 0;
}

/* Parse "* SEARCH 4 7 19" into out[] (ascending). Returns the number of ids found (max out_cap kept: the newest). */
static unsigned parse_search(const char *resp, uint32_t *newest, size_t newest_cap, size_t *newest_n)
{
    unsigned total = 0;
    *newest_n = 0;
    const char *p = strstr(resp, "* SEARCH");
    if (!p) {
        return 0;
    }
    p += 8;
    while (*p && *p != '\r' && *p != '\n') {
        char *end;
        const unsigned long id = strtoul(p, &end, 10);
        if (end == p) {
            p++;
            continue;
        }
        p = end;
        total++;
        if (*newest_n == newest_cap) {      /* keep the newest: shift window */
            memmove(newest, newest + 1, (newest_cap - 1) * sizeof(*newest));
            (*newest_n)--;
        }
        newest[(*newest_n)++] = (uint32_t)id;
    }
    return total;
}

/* Parse the FETCH responses of the header request into items[]. */
static size_t parse_fetch(const char *resp, size_t len, mail_item_t *items, size_t max)
{
    size_t count = 0;
    const char *p = resp, *end = resp + len;
    char *hdr = heap_caps_malloc(4096, MALLOC_CAP_DEFAULT);
    if (!hdr) {
        return 0;
    }
    while (p < end && count < max) {
        const char *le = strstr(p, "\r\n");
        if (!le) {
            break;
        }
        const bool is_fetch = strncmp(p, "* ", 2) == 0 && contains(p, (size_t)(le - p), " FETCH ");
        if (is_fetch && le > p && le[-1] == '}') {
            const char *brace = le - 1;
            while (brace > p && *brace != '{') brace--;
            const size_t lit_len = (size_t)strtoul(brace + 1, NULL, 10);
            const char *lit = le + 2;
            if (lit + lit_len > end) {
                break;
            }
            const char *after = lit + lit_len;
            const char *re = strstr(after, "\r\n");
            if (!re) {
                break;
            }
            mail_item_t *it = &items[count];
            memset(it, 0, sizeof(*it));
            it->uid = find_uid(p, brace);
            if (!it->uid) {
                it->uid = find_uid(after, re);
            }
            const size_t hl = lit_len < 4095 ? lit_len : 4095;
            memcpy(hdr, lit, hl);
            hdr[hl] = '\0';
            parse_headers(hdr, hl, it);
            count++;
            p = re + 2;
        } else {
            p = le + 2;
        }
    }
    free(hdr);
    return count;
}

/* ================================================================ Checking == */

typedef enum { CHECK_OK, CHECK_NOT_CONFIGURED, CHECK_AUTH_FAILED, CHECK_ERROR } check_result_t;

static void strip_spaces(char *s)
{
    char *w = s;
    for (; *s; s++) {
        if (!isspace((unsigned char)*s)) {
            *w++ = *s;
        }
    }
    *w = '\0';
}

static check_result_t check_mail(const mail_cfg_t *cfg, mail_data_t *out)
{
    char pass[MAIL_PASS_MAX];
    strlcpy(pass, cfg->pass, sizeof(pass));
    strip_spaces(pass);
    if (!cfg->user[0] || !pass[0]) {
        return CHECK_NOT_CONFIGURED;
    }

    imap_t c;
    if (imap_open(&c) != ESP_OK) {
        return CHECK_ERROR;
    }
    check_result_t result = CHECK_ERROR;

    char qu[2 * MAIL_USER_MAX + 4], qp[2 * MAIL_PASS_MAX + 4];
    if (!imap_quote(cfg->user, qu, sizeof(qu)) || !imap_quote(pass, qp, sizeof(qp))) {
        ESP_LOGW(TAG, "mail.user/mail.pass contain unsupported characters");
        result = CHECK_AUTH_FAILED;
        goto done;
    }
    imap_result_t r = imap_cmd(&c, "LOGIN %s %s", qu, qp);
    memset(qp, 0, sizeof(qp));
    memset(pass, 0, sizeof(pass));
    if (r == IMAP_NO || r == IMAP_BAD) {
        ESP_LOGW(TAG, "login rejected for %s: check the address and use an app password", cfg->user);
        result = CHECK_AUTH_FAILED;
        goto done;
    }
    if (r != IMAP_OK || imap_cmd(&c, "EXAMINE INBOX") != IMAP_OK) {
        goto done;
    }
    if (imap_cmd(&c, "UID SEARCH UNSEEN") != IMAP_OK) {
        goto done;
    }

    uint32_t newest[MAIL_MAX_ITEMS];
    size_t want = cfg->count < MAIL_MAX_ITEMS ? cfg->count : MAIL_MAX_ITEMS, n_newest;
    out->unread = parse_search(c.buf, newest, want, &n_newest);
    out->count = 0;

    if (n_newest > 0) {
        char set[MAIL_MAX_ITEMS * 12];
        size_t sl = 0;
        for (size_t i = 0; i < n_newest; i++) {
            sl += (size_t)snprintf(set + sl, sizeof(set) - sl, "%s%u", i ? "," : "", (unsigned)newest[i]);
        }
        if (imap_cmd(&c, "UID FETCH %s (BODY.PEEK[HEADER.FIELDS (FROM SUBJECT DATE)])", set) != IMAP_OK) {
            goto done;
        }
        mail_item_t tmp[MAIL_MAX_ITEMS];
        const size_t got = parse_fetch(c.buf, c.len, tmp, MAIL_MAX_ITEMS);
        /* Newest (highest UID) first. */
        for (size_t i = 0; i < got; i++) {
            size_t best = i;
            for (size_t j = i + 1; j < got; j++) {
                if (tmp[j].uid > tmp[best].uid) best = j;
            }
            if (best != i) {
                mail_item_t t = tmp[i];
                tmp[i] = tmp[best];
                tmp[best] = t;
            }
        }
        memcpy(out->items, tmp, got * sizeof(tmp[0]));
        out->count = got;
    }
    imap_cmd(&c, "LOGOUT");
    result = CHECK_OK;
done:
    imap_close(&c);
    return result;
}

/* ===================================================================== Task == */

static void publish(const mail_data_t *d)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_data = *d;
    s_have_data = true;
    xSemaphoreGive(s_lock);
}

static void set_state(mail_state_t st)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_data.state = st;
    xSemaphoreGive(s_lock);
    mail_card_push();
}

static void mail_task(void *arg)
{
    uint32_t retry_s = RETRY_MIN_S;
    mail_data_t *d = heap_caps_calloc(1, sizeof(*d), MALLOC_CAP_SPIRAM);
    for (;;) {
        mail_cfg_t cfg;
        mail_settings(&cfg);
        uint32_t wait_s = UINT32_MAX;       /* UINT32_MAX = until a setting changes or a refresh is requested */

        if (!cfg.user[0] || !cfg.pass[0]) {
            set_state(MAIL_STATE_NOT_CONFIGURED);
        } else {
            net_wait_ready(UINT32_MAX);
            xSemaphoreTake(s_lock, portMAX_DELAY);
            *d = s_data;                    /* keep the previous list if this check fails */
            xSemaphoreGive(s_lock);

            const check_result_t r = check_mail(&cfg, d);
            if (r == CHECK_OK) {
                d->state = MAIL_STATE_OK;
                d->updated = time(NULL);
                uint32_t max_uid = 0;
                for (size_t i = 0; i < d->count; i++) {
                    if (d->items[i].uid > max_uid) max_uid = d->items[i].uid;
                }
                const bool same_account = strcmp(s_baseline_user, cfg.user) == 0;
                const bool is_new = s_baseline_valid && same_account && max_uid > s_max_uid;
                if (!same_account || !s_baseline_valid) {
                    strlcpy(s_baseline_user, cfg.user, sizeof(s_baseline_user));
                    s_max_uid = max_uid;
                    s_baseline_valid = true;
                } else if (max_uid > s_max_uid) {
                    s_max_uid = max_uid;
                }
                publish(d);
                ESP_LOGI(TAG, "%u unread, %u listed%s", d->unread, (unsigned)d->count, is_new ? ", NEW MAIL" : "");
                mail_card_push();
                if (is_new) {
                    mail_notify();
                }
                retry_s = RETRY_MIN_S;
                wait_s = (uint32_t)cfg.refresh_min * 60;
            } else if (r == CHECK_AUTH_FAILED) {
                /* Do not retry on a timer: repeated bad logins can lock the account. */
                set_state(MAIL_STATE_AUTH_FAILED);
            } else {
                set_state(MAIL_STATE_ERROR);
                wait_s = retry_s;
                retry_s = retry_s * 2 > RETRY_MAX_S ? RETRY_MAX_S : retry_s * 2;
                ESP_LOGW(TAG, "check failed, retrying in %u s", (unsigned)wait_s);
            }
        }
        ulTaskNotifyTake(pdTRUE, wait_s == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait_s * 1000));
    }
}

void mail_refresh(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

static void on_setting(const char *key, void *ctx)
{
    if (strncmp(key, "mail.sound", 10) == 0) {
        mail_notify();                  /* hear the new sound or volume; no new check needed */
        return;
    }
    mail_refresh();
}

esp_err_t mail_notify(void)
{
    mail_cfg_t cfg;
    mail_settings(&cfg);
    return cfg.sound ? audio_play((sound_id_t)cfg.sound_id, cfg.volume) : ESP_OK;
}

void mail_status_text(char *out, size_t n)
{
    mail_data_t *m = malloc(sizeof(*m));         /* large: keep it off the caller's stack */
    if (!m) {
        out[0] = '\0';
        return;
    }
    const bool have = mail_get(m);
    switch (have || m->state != MAIL_STATE_NONE ? m->state : MAIL_STATE_NONE) {
    case MAIL_STATE_OK:
        snprintf(out, n, "Connected, %u unread", (unsigned)m->unread);
        break;
    case MAIL_STATE_NOT_CONFIGURED:
        snprintf(out, n, "Not set up");
        break;
    case MAIL_STATE_AUTH_FAILED:
        snprintf(out, n, "Sign-in failed: check the address and app password");
        break;
    case MAIL_STATE_ERROR:
        snprintf(out, n, "Cannot reach Gmail right now");
        break;
    default:
        snprintf(out, n, "Checking...");
        break;
    }
    free(m);
}

void mail_preview_set(const mail_data_t *d)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    publish(d);
    mail_card_push();
}

bool mail_get(mail_data_t *out)
{
    if (!s_lock) {
        memset(out, 0, sizeof(*out));   /* not started (simulator screenshots) */
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_data;
    const bool have = s_have_data;
    xSemaphoreGive(s_lock);
    return have;
}

esp_err_t mail_start(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    ESP_RETURN_ON_ERROR(settings_add_listener("mail.", on_setting, NULL), TAG, "listener");
    ESP_RETURN_ON_FALSE(xTaskCreate(mail_task, "mail", 12288, NULL, 3, &s_task) == pdPASS, ESP_ERR_NO_MEM, TAG, "task");
    return ESP_OK;
}
