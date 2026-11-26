/*
 * News headlines from RSS 2.0 and Atom feeds.
 *
 * The XML handling is deliberately small: it scans for <item>/<entry>
 * elements and picks out title, source and date. Headlines only.
 */

#include "news.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net.h"
#include "settings.h"
#include "web.h"

static const char *TAG = "news";

#define MAX_FEEDS    8
#define MAX_PER_FEED 20
#define RETRY_MIN_S  30
#define RETRY_MAX_S  600

static news_data_t s_data;
static bool s_have_data;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;

/* ----------------------------------------------------------- Text helpers --- */

static size_t utf8_encode(uint32_t cp, char *out)
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* Decode one entity starting at '&'. Returns the number of input bytes used (0 = not an entity). */
static size_t decode_entity(const char *p, const char *end, char *out, size_t *out_len)
{
    static const struct { const char *name; const char *text; } named[] = {
        { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" }, { "&nbsp;", " " },
    };
    for (size_t i = 0; i < sizeof(named) / sizeof(named[0]); i++) {
        const size_t n = strlen(named[i].name);
        if ((size_t)(end - p) >= n && strncmp(p, named[i].name, n) == 0) {
            *out_len = strlen(named[i].text);
            memcpy(out, named[i].text, *out_len);
            return n;
        }
    }
    if (p[1] == '#') {
        const char *q = p + 2;
        int base = 10;
        if (*q == 'x' || *q == 'X') {
            base = 16;
            q++;
        }
        char *num_end = NULL;
        unsigned long cp = strtoul(q, &num_end, base);
        if (num_end != q && num_end < end && *num_end == ';' && cp > 0 && cp < 0x110000) {
            *out_len = utf8_encode((uint32_t)cp, out);
            return (size_t)(num_end - p) + 1;
        }
    }
    return 0;
}

/* Cut a UTF-8 string to at most max bytes without splitting a character. */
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

/* Copy element text to out: trims, joins lines, decodes entities, unwraps CDATA. */
static void copy_text(const char *in, const char *in_end, char *out, size_t out_size)
{
    size_t n = 0;
    while (in < in_end && isspace((unsigned char)*in)) {
        in++;
    }
    while (in_end > in && isspace((unsigned char)in_end[-1])) {
        in_end--;
    }
    bool cdata = false;
    if ((size_t)(in_end - in) >= 12 && strncmp(in, "<![CDATA[", 9) == 0) {
        cdata = true;
        in += 9;
        if (in_end - in >= 3 && strncmp(in_end - 3, "]]>", 3) == 0) {
            in_end -= 3;
        }
    }
    bool last_space = true;
    while (in < in_end && n + 5 < out_size) {
        char buf[4];
        size_t len = 1;
        buf[0] = *in;
        size_t used = 1;
        if (!cdata && *in == '&') {
            size_t u = decode_entity(in, in_end, buf, &len);
            if (u) {
                used = u;
            }
        }
        if (len == 1 && isspace((unsigned char)buf[0])) {
            if (!last_space) {
                out[n++] = ' ';
            }
            last_space = true;
        } else {
            memcpy(out + n, buf, len);
            n += len;
            last_space = false;
        }
        in += used;
    }
    while (n > 0 && out[n - 1] == ' ') {
        n--;
    }
    out[n] = '\0';
}

/* ------------------------------------------------------------------- XML --- */

/*
 * Find the next <tag ...>inner</tag> at or after p. Returns the element start,
 * or NULL. inner/inner_end delimit the content, after points past the closing tag.
 */
static const char *next_element(const char *p, const char *tag, const char **inner, const char **inner_end,
                                const char **after)
{
    const size_t tl = strlen(tag);
    while ((p = strchr(p, '<')) != NULL) {
        if (strncmp(p + 1, tag, tl) == 0) {
            const char c = p[1 + tl];
            if (c == '>' || c == ' ' || c == '/' || c == '\t' || c == '\n' || c == '\r') {
                break;
            }
        }
        p++;
    }
    if (!p) {
        return NULL;
    }
    const char *gt = strchr(p, '>');
    if (!gt) {
        return NULL;
    }
    if (gt[-1] == '/') {                        /* <tag ... /> */
        *inner = *inner_end = gt;
        *after = gt + 1;
        return p;
    }
    char close[40];
    snprintf(close, sizeof(close), "</%s>", tag);
    const char *end = strstr(gt + 1, close);
    if (!end) {
        return NULL;
    }
    *inner = gt + 1;
    *inner_end = end;
    *after = end + strlen(close);
    return p;
}

static bool element_text(const char *block, const char *block_end, const char *tag, char *out, size_t out_size)
{
    const char *inner, *inner_end, *after;
    const char *e = next_element(block, tag, &inner, &inner_end, &after);
    if (!e || e >= block_end) {
        return false;
    }
    copy_text(inner, inner_end, out, out_size);
    return true;
}

/* Parse the items of one feed document into out[] (at most max). Returns the number found. */
static size_t parse_feed(const char *xml, uint8_t feed, news_item_t *out, size_t max)
{
    size_t count = 0;
    const char *p = xml;
    while (count < max) {
        const char *inner, *inner_end, *after;
        const char *item = next_element(p, "item", &inner, &inner_end, &after);
        if (!item) {
            item = next_element(p, "entry", &inner, &inner_end, &after);     /* Atom */
        }
        if (!item) {
            break;
        }
        p = after;

        news_item_t *it = &out[count];
        memset(it, 0, sizeof(*it));
        it->feed = feed;
        if (!element_text(inner, inner_end, "title", it->title, sizeof(it->title)) || !it->title[0]) {
            continue;
        }

        /* <source> in RSS holds the publisher name; skip Atom's nested <source> blocks. */
        const char *si, *se, *sa;
        const char *src = next_element(inner, "source", &si, &se, &sa);
        if (src && src < inner_end && (memchr(si, '<', se - si) == NULL || strncmp(si, "<![CDATA[", 9) == 0)) {
            copy_text(si, se, it->source, sizeof(it->source));
        }
        if (it->source[0]) {                     /* "Headline - Publisher" -> "Headline" */
            char suffix[NEWS_SOURCE_MAX + 4];
            snprintf(suffix, sizeof(suffix), " - %s", it->source);
            const size_t tl = strlen(it->title), sl = strlen(suffix);
            if (tl > sl && strcmp(it->title + tl - sl, suffix) == 0) {
                it->title[tl - sl] = '\0';
            }
        }
        utf8_trim(it->title, NEWS_TITLE_MAX - 1);
        utf8_trim(it->source, NEWS_SOURCE_MAX - 1);

        char date[48] = "";
        if (element_text(inner, inner_end, "pubDate", date, sizeof(date)) ||
            element_text(inner, inner_end, "published", date, sizeof(date)) ||
            element_text(inner, inner_end, "updated", date, sizeof(date)) ||
            element_text(inner, inner_end, "dc:date", date, sizeof(date))) {
            it->published = web_parse_date(date);
        }
        count++;
    }
    return count;
}

/* --------------------------------------------------------------- Fetching --- */

static int cmp_newest_first(const void *a, const void *b)
{
    const news_item_t *x = a, *y = b;
    if (x->published != y->published) {
        return x->published < y->published ? 1 : -1;
    }
    return (int)x->feed - (int)y->feed;
}

static esp_err_t update(void)
{
    news_cfg_t cfg;
    news_settings(&cfg);

    news_item_t *all = heap_caps_malloc(sizeof(news_item_t) * MAX_FEEDS * MAX_PER_FEED, MALLOC_CAP_SPIRAM);
    ESP_RETURN_ON_FALSE(all, ESP_ERR_NO_MEM, TAG, "no memory");
    size_t total = 0;
    int feeds = 0, ok = 0;

    char *list = strdup(cfg.feeds);
    char *save = NULL;
    for (char *url = strtok_r(list, " \t\r\n", &save); url && feeds < MAX_FEEDS; url = strtok_r(NULL, " \t\r\n", &save)) {
        const uint8_t idx = (uint8_t)feeds++;
        web_response_t resp;
        esp_err_t err = web_get(url, &resp);
        if (err != ESP_OK || resp.status != 200) {
            ESP_LOGW(TAG, "feed %d failed (%s, HTTP %d): %s", idx, esp_err_to_name(err), resp.status, url);
            web_response_free(&resp);
            continue;
        }
        size_t n = parse_feed(resp.body, idx, all + total, cfg.count < MAX_PER_FEED ? cfg.count : MAX_PER_FEED);
        ESP_LOGI(TAG, "feed %d: %u headlines (%u bytes)", idx, (unsigned)n, (unsigned)resp.len);
        total += n;
        ok++;
        web_response_free(&resp);
    }
    free(list);

    if (feeds > 0 && ok == 0) {
        free(all);
        return ESP_FAIL;
    }

    qsort(all, total, sizeof(news_item_t), cmp_newest_first);

    news_data_t *d = heap_caps_calloc(1, sizeof(*d), MALLOC_CAP_SPIRAM);
    if (!d) {
        free(all);
        return ESP_ERR_NO_MEM;
    }
    d->updated = time(NULL);
    for (size_t i = 0; i < total && d->count < NEWS_MAX_ITEMS; i++) {
        bool dup = false;
        for (size_t j = 0; j < d->count; j++) {
            if (strcmp(d->items[j].title, all[i].title) == 0) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            d->items[d->count++] = all[i];
        }
    }
    free(all);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_data = *d;
    s_have_data = true;
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "%u headlines from %d feed(s)", (unsigned)d->count, ok);
    free(d);
    return ESP_OK;
}

/* ------------------------------------------------------------------ Task --- */

static void news_task(void *arg)
{
    uint32_t retry_s = RETRY_MIN_S;
    for (;;) {
        net_wait_ready(UINT32_MAX);
        uint32_t wait_s;
        if (update() == ESP_OK) {
            news_card_push();
            news_cfg_t cfg;
            news_settings(&cfg);
            wait_s = (uint32_t)cfg.refresh_min * 60;
            retry_s = RETRY_MIN_S;
        } else {
            wait_s = retry_s;
            retry_s = retry_s * 2 > RETRY_MAX_S ? RETRY_MAX_S : retry_s * 2;
            ESP_LOGW(TAG, "update failed, retrying in %u s", (unsigned)wait_s);
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_s * 1000));
    }
}

void news_refresh(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

static void on_setting(const char *key, void *ctx)
{
    news_refresh();
}

bool news_get(news_data_t *out)
{
    if (!s_lock) {
        return false;                   /* not started (simulator screenshots) */
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool have = s_have_data;
    if (have) {
        *out = s_data;
    }
    xSemaphoreGive(s_lock);
    return have;
}

esp_err_t news_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    ESP_RETURN_ON_ERROR(settings_add_listener("news.", on_setting, NULL), TAG, "listener");
    ESP_RETURN_ON_FALSE(xTaskCreate(news_task, "news", 10240, NULL, 3, &s_task) == pdPASS, ESP_ERR_NO_MEM, TAG, "task");
    return ESP_OK;
}
