/*
 * Spotify: now playing, the queue, cover art and playback controls, through the
 * Spotify Web API.
 *
 * Login is PKCE, so the device holds no client secret: tools/spotify_login.py gets a
 * refresh token once on a PC, and the device stores the client id and refresh token in
 * settings. Access tokens are refreshed here when they expire. If Spotify rotates the
 * refresh token, the new one is saved.
 *
 * Playback is polled every spotify.poll_s seconds. Controls are queued and sent by the
 * task, so the UI never waits for the network.
 */

#include "spotify.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "art_cache.h"
#include "cJSON.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net.h"
#include "sdcard.h"
#include "settings.h"
#include "web.h"

static const char *TAG = "spotify";

#define API_URL        "https://api.spotify.com/v1/"
#define TOKEN_URL      "https://accounts.spotify.com/api/token"
#define ART_TARGET_PX  300          /* Spotify offers 640, 300 and 64 px; the UI shows about 280 px */
#define URL_MAX        256
#define ACCESS_MAX     512
#define RETRY_MIN_S    15
#define RETRY_MAX_S    600
#define REFRESH_EARLY_US (60LL * 1000000)   /* refresh the access token a minute before it ends */
#define NO_COMMAND     (-1)
/* The queue lists every track with its metadata (~3 KB each), so it needs far more than a player poll. */
#define QUEUE_MAX_BYTES   (512 * 1024)
#define PLAYER_MAX_BYTES  (64 * 1024)
#define QUEUE_REFRESH_US  (30LL * 1000000)  /* re-read the queue this often while the same track plays */

/* Guarded by s_lock: the snapshot, the cover art and the pending command. */
static SemaphoreHandle_t s_lock;
static spotify_data_t s_data;
static uint16_t *s_art;
static uint16_t s_art_w, s_art_h;
static uint32_t s_art_seq;
static int s_pending = NO_COMMAND;

static TaskHandle_t s_task;

/* Task-only state. */
static char s_access[ACCESS_MAX];
static char s_access_rt[SPOTIFY_TOKEN_MAX];   /* refresh token the access token came from */
static int64_t s_access_until_us;
static char s_art_url[URL_MAX];                        /* URL of the art in s_art */
static char s_auth_msg[64];                            /* why the last login failed; "" = no login error */
static char s_queue_track[48];                         /* track id the cached queue belongs to */
static int64_t s_queue_at_us;                          /* when the queue was last read */
static spotify_track_t s_queue_cache[SPOTIFY_QUEUE_MAX];
static size_t s_queue_cache_n;

/* ------------------------------------------------------------- Helpers --- */

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

/* Set the status line (and connection flags) without touching the rest of the snapshot. */
static void set_status(const char *msg, bool configured, bool connected)
{
    lock();
    s_data.configured = configured;
    s_data.connected = connected;
    snprintf(s_data.status, sizeof(s_data.status), "%s", msg);
    unlock();
    spotify_card_push();
}

/* Human-readable reason for a failed request. */
static void http_text(esp_err_t err, int status, bool control, char *out, size_t n)
{
    if (err != ESP_OK) {
        snprintf(out, n, "Spotify unreachable (%s)", esp_err_to_name(err));
    } else if (status == 401) {
        snprintf(out, n, "Spotify login failed: run tools/spotify_login.py");
    } else if (status == 403) {
        snprintf(out, n, "Spotify refused this (Premium or scope?)");
    } else if (status == 404 && control) {
        snprintf(out, n, "No active device: start Spotify on one");
    } else if (status == 429) {
        snprintf(out, n, "Spotify rate limit, retrying");
    } else if (status >= 500) {
        snprintf(out, n, "Spotify server error (HTTP %d)", status);
    } else {
        snprintf(out, n, "Spotify error (HTTP %d)", status);
    }
}

/* Status line for a failed call: a login problem wins over the generic text. Task context only. */
static void report(esp_err_t err, int status, bool control, char *out, size_t n)
{
    if (s_auth_msg[0]) {
        snprintf(out, n, "%s", s_auth_msg);
    } else {
        http_text(err, status, control, out, n);
    }
}

static bool json_string(const cJSON *obj, const char *key, char *out, size_t n)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsString(v) && v->valuestring) {
        snprintf(out, n, "%s", v->valuestring);
        return true;
    }
    out[0] = '\0';
    return false;
}

static void join_artists(const cJSON *track, char *out, size_t n)
{
    out[0] = '\0';
    const cJSON *a;
    cJSON_ArrayForEach(a, cJSON_GetObjectItemCaseSensitive(track, "artists")) {
        char name[SPOTIFY_TEXT_MAX];
        if (json_string(a, "name", name, sizeof(name)) && name[0]) {
            if (out[0]) {
                strlcat(out, ", ", n);
            }
            strlcat(out, name, n);
        }
    }
}

/* Pick the image closest to ART_TARGET_PX. Returns its URL, or NULL. */
static const char *pick_image(const cJSON *images)
{
    const char *best = NULL;
    int best_diff = INT_MAX;
    const cJSON *img;
    cJSON_ArrayForEach(img, images) {
        const cJSON *w = cJSON_GetObjectItemCaseSensitive(img, "width");
        const cJSON *url = cJSON_GetObjectItemCaseSensitive(img, "url");
        if (!cJSON_IsNumber(w) || !cJSON_IsString(url) || !url->valuestring) {
            continue;
        }
        const int diff = abs(w->valueint - ART_TARGET_PX);
        if (diff < best_diff) {
            best_diff = diff;
            best = url->valuestring;
        }
    }
    return best;
}

/* ------------------------------------------------------------- HTTP --- */

/* One request. Auth header only when auth is set. Body is sent for POST/PUT (also when empty). */
static esp_err_t http(const char *method, const char *url, const char *auth, const char *ctype, const char *body,
                      size_t max_bytes, web_response_t *resp)
{
    web_header_t hdr[2];
    size_t n = 0;
    char bearer[ACCESS_MAX + 16];
    if (auth) {
        snprintf(bearer, sizeof(bearer), "Bearer %s", auth);
        hdr[n++] = (web_header_t){ .name = "Authorization", .value = bearer };
    }
    if (ctype) {
        hdr[n++] = (web_header_t){ .name = "Content-Type", .value = ctype };
    }
    const web_request_t req = {
        .method = method,
        .url = url,
        .headers = hdr,
        .header_count = n,
        .body = body,
        .timeout_ms = 10000,
        .max_bytes = max_bytes,
    };
    return web_request(&req, resp);
}

/* Get an access token. force = ignore the cached one. Saves a rotated refresh token. */
static esp_err_t ensure_token(bool force)
{
    spotify_cfg_t cfg;
    spotify_settings(&cfg);
    const bool same_login = strcmp(cfg.refresh_token, s_access_rt) == 0;
    if (!force && same_login && s_access[0] && esp_timer_get_time() < s_access_until_us) {
        return ESP_OK;
    }
    s_auth_msg[0] = '\0';

    char rt_enc[SPOTIFY_TOKEN_MAX * 3], id_enc[SPOTIFY_ID_MAX * 3];
    web_url_encode(cfg.refresh_token, rt_enc, sizeof(rt_enc));
    web_url_encode(cfg.client_id, id_enc, sizeof(id_enc));
    char body[sizeof(rt_enc) + sizeof(id_enc) + 96];
    snprintf(body, sizeof(body), "grant_type=refresh_token&refresh_token=%s&client_id=%s", rt_enc, id_enc);

    web_response_t r;
    esp_err_t err = http("POST", TOKEN_URL, NULL, "application/x-www-form-urlencoded", body, PLAYER_MAX_BYTES, &r);
    if (err != ESP_OK) {
        web_response_free(&r);
        return err;
    }
    cJSON *j = (r.status == 200 && r.body) ? cJSON_Parse(r.body) : NULL;
    if (!j) {
        char reason[24] = "";
        cJSON *e = r.body ? cJSON_Parse(r.body) : NULL;
        if (e) {
            json_string(e, "error", reason, sizeof(reason));
            cJSON_Delete(e);
        }
        ESP_LOGW(TAG, "token refresh failed: HTTP %d %s", r.status, reason);
        if (strcmp(reason, "invalid_grant") == 0) {
            snprintf(s_auth_msg, sizeof(s_auth_msg), "Spotify login expired: run tools/spotify_login.py");
        } else if (strcmp(reason, "invalid_client") == 0) {
            snprintf(s_auth_msg, sizeof(s_auth_msg), "Client ID rejected: check spotify.client_id");
        } else {
            snprintf(s_auth_msg, sizeof(s_auth_msg), "Spotify login failed (HTTP %d)", r.status);
        }
        web_response_free(&r);
        return ESP_FAIL;
    }

    const cJSON *acc = cJSON_GetObjectItemCaseSensitive(j, "access_token");
    const cJSON *secs = cJSON_GetObjectItemCaseSensitive(j, "expires_in");
    if (!cJSON_IsString(acc) || !acc->valuestring) {
        cJSON_Delete(j);
        web_response_free(&r);
        return ESP_ERR_INVALID_RESPONSE;
    }
    snprintf(s_access, sizeof(s_access), "%s", acc->valuestring);
    const int lifetime = cJSON_IsNumber(secs) ? secs->valueint : 3600;
    s_access_until_us = esp_timer_get_time() + (int64_t)lifetime * 1000000 - REFRESH_EARLY_US;

    char rotated[SPOTIFY_TOKEN_MAX];
    if (json_string(j, "refresh_token", rotated, sizeof(rotated)) && rotated[0] &&
        strcmp(rotated, cfg.refresh_token) != 0) {
        if (settings_set_value("spotify.refresh_token", rotated) == ESP_OK) {
            ESP_LOGI(TAG, "refresh token rotated and saved");
        }
        snprintf(s_access_rt, sizeof(s_access_rt), "%s", rotated);
    } else {
        snprintf(s_access_rt, sizeof(s_access_rt), "%s", cfg.refresh_token);
    }
    cJSON_Delete(j);
    web_response_free(&r);
    return ESP_OK;
}

/* Web API call. A 401 refreshes the token and repeats the call once. resp is always initialised. */
static esp_err_t api(const char *method, const char *path, size_t max_bytes, web_response_t *resp)
{
    memset(resp, 0, sizeof(*resp));
    char url[URL_MAX];
    snprintf(url, sizeof(url), API_URL "%s", path);
    const bool body = strcmp(method, "GET") != 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        esp_err_t err = ensure_token(attempt > 0);
        if (err != ESP_OK) {
            return err;
        }
        err = http(method, url, s_access, body ? "application/json" : NULL, body ? "" : NULL, max_bytes, resp);
        if (err != ESP_OK || resp->status != 401) {
            return err;
        }
        web_response_free(resp);
    }
    return ESP_ERR_INVALID_RESPONSE;
}

/* ------------------------------------------------------------ Parsing --- */

static void parse_now_playing(const cJSON *root, spotify_data_t *d, char *art_url, size_t art_n,
                              char *track_id, size_t id_n)
{
    const cJSON *playing = cJSON_GetObjectItemCaseSensitive(root, "is_playing");
    d->playing = cJSON_IsTrue(playing);
    const cJSON *progress = cJSON_GetObjectItemCaseSensitive(root, "progress_ms");
    d->position_s = cJSON_IsNumber(progress) ? (uint32_t)progress->valueint / 1000 : 0;

    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, "item");
    if (!cJSON_IsObject(item)) {
        d->has_track = false;                       /* nothing loaded (e.g. an ad) */
        return;
    }
    d->has_track = true;
    json_string(item, "id", track_id, id_n);
    json_string(item, "name", d->now.title, sizeof(d->now.title));
    const cJSON *dur = cJSON_GetObjectItemCaseSensitive(item, "duration_ms");
    d->length_s = cJSON_IsNumber(dur) ? (uint32_t)dur->valueint / 1000 : 0;

    const cJSON *images = NULL;
    char type[16] = "";
    json_string(item, "type", type, sizeof(type));
    if (strcmp(type, "episode") == 0) {         /* podcast: show name in place of artist and album */
        const cJSON *show = cJSON_GetObjectItemCaseSensitive(item, "show");
        json_string(show, "name", d->now.artists, sizeof(d->now.artists));
        json_string(show, "name", d->now.album, sizeof(d->now.album));
        images = cJSON_GetObjectItemCaseSensitive(item, "images");
    } else {
        join_artists(item, d->now.artists, sizeof(d->now.artists));
        const cJSON *album = cJSON_GetObjectItemCaseSensitive(item, "album");
        json_string(album, "name", d->now.album, sizeof(d->now.album));
        images = cJSON_GetObjectItemCaseSensitive(album, "images");
    }
    const char *url = pick_image(images);
    snprintf(art_url, art_n, "%s", url ? url : "");
}

static void parse_queue(const cJSON *root, spotify_data_t *d)
{
    size_t n = 0;
    const cJSON *t;
    cJSON_ArrayForEach(t, cJSON_GetObjectItemCaseSensitive(root, "queue")) {
        if (n >= SPOTIFY_QUEUE_MAX) {
            break;
        }
        json_string(t, "name", d->queue[n].title, sizeof(d->queue[n].title));
        join_artists(t, d->queue[n].artists, sizeof(d->queue[n].artists));
        n++;
    }
    d->queue_n = n;
}

/* ---------------------------------------------------------------- Art --- */

/* Decode a JPEG to a square RGB565 image in PSRAM. The caller frees *out. */
static esp_err_t decode_art(const uint8_t *jpg, size_t len, uint16_t **out, uint16_t *w, uint16_t *h)
{
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    jpeg_dec_handle_t dec = NULL;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) {
        return ESP_FAIL;
    }
    esp_err_t err = ESP_FAIL;
    jpeg_dec_io_t io = { .inbuf = (uint8_t *)jpg, .inbuf_len = (int)len };
    jpeg_dec_header_info_t info;
    int out_len = 0;
    if (jpeg_dec_parse_header(dec, &io, &info) == JPEG_ERR_OK &&
        info.width > 0 && info.width <= SPOTIFY_ART_MAX_PX &&
        info.height > 0 && info.height <= SPOTIFY_ART_MAX_PX &&
        jpeg_dec_get_outbuf_len(dec, &out_len) == JPEG_ERR_OK && out_len > 0) {
        uint8_t *buf = heap_caps_aligned_calloc(16, 1, (size_t)out_len, MALLOC_CAP_SPIRAM);
        if (!buf) {
            err = ESP_ERR_NO_MEM;
        } else {
            io.outbuf = buf;
            io.out_size = out_len;
            if (jpeg_dec_process(dec, &io) == JPEG_ERR_OK) {
                *out = (uint16_t *)buf;
                *w = (uint16_t)info.width;
                *h = (uint16_t)info.height;
                err = ESP_OK;
            } else {
                free(buf);
            }
        }
    }
    jpeg_dec_close(dec);
    return err;
}

/* Replace the cover art (px may be NULL to clear it). */
static void set_art(uint16_t *px, uint16_t w, uint16_t h)
{
    lock();
    uint16_t *old = s_art;
    s_art = px;
    s_art_w = w;
    s_art_h = h;
    s_data.art_id = px ? ++s_art_seq : 0;
    unlock();
    free(old);
}

/* Load the art from the SD cache or the network, decode it and make it current. */
static esp_err_t load_art(const char *url)
{
    uint8_t *jpg = NULL;
    size_t jlen = 0;
    if (!(sdcard_mounted() && art_cache_get(url, &jpg, &jlen) == ESP_OK)) {
        web_response_t r;
        const esp_err_t err = web_get(url, &r);
        if (err != ESP_OK || r.status != 200 || !r.body || r.len == 0) {
            ESP_LOGW(TAG, "art download failed (HTTP %d)", r.status);
            web_response_free(&r);
            return ESP_FAIL;
        }
        jpg = (uint8_t *)r.body;            /* ownership moves here; freed below */
        jlen = r.len;
        r.body = NULL;
        if (sdcard_mounted() && art_cache_put(url, jpg, jlen) != ESP_OK) {
            ESP_LOGW(TAG, "art not cached on the SD card");
        }
    }
    uint16_t *px = NULL;
    uint16_t w = 0, h = 0;
    const esp_err_t err = decode_art(jpg, jlen, &px, &w, &h);
    free(jpg);
    if (err == ESP_OK) {
        set_art(px, w, h);
    } else {
        ESP_LOGW(TAG, "art decode failed: %s", esp_err_to_name(err));
    }
    return err;
}

/* ----------------------------------------------------------- Polling --- */

/* Read the queue into d. Returns false (and logs why) when it could not be read. */
static bool read_queue(spotify_data_t *d)
{
    web_response_t q;
    const esp_err_t err = api("GET", "me/player/queue", QUEUE_MAX_BYTES, &q);
    bool ok = err == ESP_OK && q.status == 200 && q.body;
    if (ok) {
        cJSON *root = cJSON_Parse(q.body);
        if (root) {
            parse_queue(root, d);
            cJSON_Delete(root);
        } else {
            ESP_LOGW(TAG, "queue: JSON parse failed (%u bytes)", (unsigned)q.len);
            ok = false;
        }
    } else {
        ESP_LOGW(TAG, "queue: %s (HTTP %d, %s)", err == ESP_OK ? "not read" : "request failed",
                 q.status, esp_err_to_name(err));
    }
    web_response_free(&q);
    return ok;
}

static esp_err_t poll(void)
{
    spotify_data_t d;
    memset(&d, 0, sizeof(d));
    d.configured = true;
    char art_url[URL_MAX] = "";

    web_response_t r;
    esp_err_t err = api("GET", "me/player", PLAYER_MAX_BYTES, &r);
    if (err != ESP_OK || (r.status != 200 && r.status != 204)) {
        char msg[64];
        report(err, r.status, false, msg, sizeof(msg));
        ESP_LOGW(TAG, "player poll: %s", msg);
        web_response_free(&r);
        lock();
        s_data.configured = true;
        s_data.connected = false;
        snprintf(s_data.status, sizeof(s_data.status), "%s", msg);
        unlock();
        spotify_card_push();
        return err != ESP_OK ? err : ESP_FAIL;
    }
    char track_id[48] = "";
    if (r.status == 200 && r.body) {                /* 204 = nothing playing */
        cJSON *root = cJSON_Parse(r.body);
        if (root) {
            parse_now_playing(root, &d, art_url, sizeof(art_url), track_id, sizeof(track_id));
            cJSON_Delete(root);
        }
    }
    web_response_free(&r);

    if (!d.has_track) {
        s_queue_track[0] = '\0';                /* the next track starts a fresh queue read */
        s_queue_cache_n = 0;
    } else {
        const bool changed = strcmp(track_id, s_queue_track) != 0;
        const bool stale = esp_timer_get_time() - s_queue_at_us >= QUEUE_REFRESH_US;
        if (changed || stale) {
            if (read_queue(&d)) {
                snprintf(s_queue_track, sizeof(s_queue_track), "%s", track_id);
                s_queue_at_us = esp_timer_get_time();
                memcpy(s_queue_cache, d.queue, sizeof(d.queue));
                s_queue_cache_n = d.queue_n;
            } else if (changed) {
                s_queue_cache_n = 0;             /* do not show the previous track's queue */
            }
        }
        if (d.queue_n == 0 && s_queue_cache_n) {
            memcpy(d.queue, s_queue_cache, sizeof(d.queue));
            d.queue_n = s_queue_cache_n;
        }
    }

    d.connected = true;
    d.updated = time(NULL);

    /* Cover art: only fetched when the track's image changes. */
    if (strcmp(art_url, s_art_url) != 0) {
        if (!art_url[0]) {
            set_art(NULL, 0, 0);
            s_art_url[0] = '\0';
        } else if (load_art(art_url) == ESP_OK) {
            snprintf(s_art_url, sizeof(s_art_url), "%s", art_url);
        }
    }

    lock();
    const uint32_t art_id = s_data.art_id;      /* set by set_art(), keep it */
    s_data = d;
    s_data.art_id = art_id;
    unlock();
    spotify_card_push();
    return ESP_OK;
}

/* ---------------------------------------------------------- Controls --- */

static esp_err_t control(spotify_cmd_t cmd)
{
    lock();
    const bool playing = s_data.playing;
    unlock();

    const char *method = "POST";
    const char *path = "me/player/next";
    switch (cmd) {
    case SPOTIFY_CMD_PLAY_PAUSE:
        method = "PUT";
        path = playing ? "me/player/pause" : "me/player/play";
        break;
    case SPOTIFY_CMD_NEXT:
        break;
    case SPOTIFY_CMD_PREVIOUS:
        path = "me/player/previous";
        break;
    }

    web_response_t r;
    const esp_err_t err = api(method, path, PLAYER_MAX_BYTES, &r);
    const bool ok = err == ESP_OK && (r.status == 200 || r.status == 202 || r.status == 204);
    char msg[64] = "";
    if (!ok) {
        report(err, r.status, true, msg, sizeof(msg));
        ESP_LOGW(TAG, "%s: %s", path, msg);
        lock();
        snprintf(s_data.status, sizeof(s_data.status), "%s", msg);
        unlock();
        spotify_card_push();
    }
    web_response_free(&r);
    return ok ? ESP_OK : ESP_FAIL;
}

static bool take_command(spotify_cmd_t *out)
{
    bool have = false;
    lock();
    if (s_pending != NO_COMMAND) {
        *out = (spotify_cmd_t)s_pending;
        s_pending = NO_COMMAND;
        have = true;
    }
    unlock();
    return have;
}

/* ------------------------------------------------------------- Task --- */

static void spotify_task(void *arg)
{
    uint32_t retry_s = RETRY_MIN_S;
    for (;;) {
        spotify_cfg_t cfg;
        spotify_settings(&cfg);
        if (!cfg.client_id[0] || !cfg.refresh_token[0]) {
            set_status("Spotify not set up: run tools/spotify_login.py", false, false);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);     /* woken when a spotify.* setting changes */
            continue;
        }
        net_wait_ready(UINT32_MAX);

        spotify_cmd_t cmd;
        if (take_command(&cmd)) {
            control(cmd);
            vTaskDelay(pdMS_TO_TICKS(400));              /* give Spotify a moment before reading back */
        }

        uint32_t wait_s;
        if (poll() == ESP_OK) {
            spotify_settings(&cfg);
            wait_s = cfg.poll_s;
            retry_s = RETRY_MIN_S;
        } else {
            wait_s = retry_s;
            retry_s = retry_s * 2 > RETRY_MAX_S ? RETRY_MAX_S : retry_s * 2;
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_s * 1000));
    }
}

static void on_setting(const char *key, void *ctx)
{
    spotify_refresh();
}

/* ----------------------------------------------------------- Public --- */

esp_err_t spotify_start(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    ESP_RETURN_ON_ERROR(settings_add_listener("spotify.", on_setting, NULL), TAG, "listener");
    ESP_RETURN_ON_FALSE(xTaskCreate(spotify_task, "spotify", 24576, NULL, 3, &s_task) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "task");
    return ESP_OK;
}

bool spotify_get(spotify_data_t *out)
{
    if (!s_lock) {
        memset(out, 0, sizeof(*out));   /* not started (simulator screenshots) */
        return true;
    }
    lock();
    *out = s_data;
    unlock();
    return true;
}

void spotify_refresh(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

esp_err_t spotify_control(spotify_cmd_t cmd)
{
    spotify_cfg_t cfg;
    spotify_settings(&cfg);
    if (!cfg.client_id[0] || !cfg.refresh_token[0] || !s_task) {
        return ESP_ERR_INVALID_STATE;
    }
    lock();
    s_pending = (int)cmd;                        /* one slot: a newer tap replaces an unsent one */
    unlock();
    xTaskNotifyGive(s_task);
    return ESP_OK;
}

uint32_t spotify_copy_art(uint32_t have_id, uint16_t *dst, uint16_t *w, uint16_t *h)
{
    if (!s_lock) {
        return 0;
    }
    lock();
    const uint32_t id = s_data.art_id;
    if (s_art && id != have_id && dst) {
        memcpy(dst, s_art, (size_t)s_art_w * s_art_h * sizeof(uint16_t));
        *w = s_art_w;
        *h = s_art_h;
    }
    unlock();
    return id;
}

void spotify_status_text(char *out, size_t n)
{
    spotify_data_t *d = malloc(sizeof(*d));     /* large: keep it off the caller's stack */
    if (!d) {
        out[0] = '\0';
        return;
    }
    spotify_get(d);
    if (!d->configured) {
        snprintf(out, n, "Not set up");
    } else if (d->status[0]) {
        snprintf(out, n, "%s", d->status);
    } else if (d->connected) {
        snprintf(out, n, d->has_track ? "Connected" : "Connected, idle");
    } else {
        snprintf(out, n, "Connecting...");
    }
    free(d);
}

void spotify_preview_set(const spotify_data_t *d)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    lock();
    s_data = *d;
    unlock();
    spotify_card_push();
}
