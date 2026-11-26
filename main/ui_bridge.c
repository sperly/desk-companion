#include "ui_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "desk_events.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lvgl.h"
#include "mail.h"
#include "net.h"
#include "news.h"
#include "settings.h"
#include "spotify.h"
#include "ui.h"
#include "weather.h"

static const char *TAG = "ui_bridge";

/* ---- data -> UI. Each push copies the module data first, then updates under the LVGL lock. ---- */

static void push_weather(void)
{
    weather_data_t w;
    const bool have = weather_get(&w);
    if (board_lvgl_lock(1000)) {
        ui_update_weather(have ? &w : NULL);
        board_lvgl_unlock();
    }
}

static void push_news(void)
{
    news_data_t *n = heap_caps_malloc(sizeof(*n), MALLOC_CAP_SPIRAM);
    if (!n) {
        return;
    }
    const bool have = news_get(n);
    if (board_lvgl_lock(1000)) {
        ui_update_news(have ? n : NULL);
        board_lvgl_unlock();
    }
    free(n);
}

static void push_mail(void)
{
    mail_data_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    if (!m) {
        return;
    }
    mail_get(m);
    if (board_lvgl_lock(1000)) {
        ui_update_mail(m);
        board_lvgl_unlock();
    }
    free(m);
}

/* Cover art pixels for the UI. Written and read only under the LVGL lock. */
static uint16_t *s_art_px;
static uint32_t s_art_id;                   /* id of the pixels in s_art_px; 0 = none shown */

static void spotify_to_ui(const spotify_data_t *d, ui_spotify_t *u)
{
    memset(u, 0, sizeof(*u));
    u->valid = d->has_track;
    u->playing = d->playing;
    snprintf(u->status, sizeof(u->status), "%s", d->status);
    snprintf(u->title, sizeof(u->title), "%s", d->now.title);
    snprintf(u->artist, sizeof(u->artist), "%s", d->now.artists);
    snprintf(u->album, sizeof(u->album), "%s", d->now.album);
    u->pos_s = d->position_s;
    u->len_s = d->length_s;
    u->queue_n = d->queue_n;
    for (size_t i = 0; i < d->queue_n && i < UI_QUEUE_MAX; i++) {
        snprintf(u->queue[i].title, sizeof(u->queue[i].title), "%s", d->queue[i].title);
        snprintf(u->queue[i].artist, sizeof(u->queue[i].artist), "%s", d->queue[i].artists);
    }
}

static void push_spotify(void)
{
    spotify_data_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    ui_spotify_t *u = heap_caps_malloc(sizeof(*u), MALLOC_CAP_SPIRAM);
    if (!d || !u) {
        free(d);
        free(u);
        return;
    }
    spotify_get(d);
    spotify_to_ui(d, u);
    if (!s_art_px) {
        s_art_px = heap_caps_malloc(SPOTIFY_ART_MAX_PX * SPOTIFY_ART_MAX_PX * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (board_lvgl_lock(1000)) {
        ui_update_spotify(u);
        if (s_art_px) {
            uint16_t w = 0, h = 0;
            const uint32_t id = spotify_copy_art(s_art_id, s_art_px, &w, &h);
            if (id == 0) {
                ui_update_spotify_art(NULL, 0, 0);
                s_art_id = 0;
            } else if (id != s_art_id && w && h) {
                ui_update_spotify_art(s_art_px, w, h);
                s_art_id = id;
            }
        }
        board_lvgl_unlock();
    }
    free(d);
    free(u);
}

static void on_data_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    switch (id) {
    case DESK_DATA_WEATHER: push_weather(); break;
    case DESK_DATA_NEWS:    push_news();    break;
    case DESK_DATA_MAIL:    push_mail();    break;
    case DESK_DATA_SPOTIFY: push_spotify(); break;
    default: break;
    }
}

/* ---- settings -> UI ---- */

static void on_ui_setting(const char *key, void *ctx)
{
    settings_t cfg;
    settings_get(&cfg);
    if (board_lvgl_lock(1000)) {
        ui_set_theme(cfg.ui_theme);
        board_lvgl_unlock();
        ESP_LOGI(TAG, "theme: %s", ui_theme_name(ui_get_theme()));
    }
}

/* ---- settings sheet -> device. Called from the LVGL task, so no lock is taken here. ---- */

static void host_set_theme(int idx)
{
    /* The enum name matches case-insensitively; the listener above applies the theme. */
    if (settings_set_value("ui.theme", ui_theme_name(idx)) != ESP_OK) {
        ESP_LOGW(TAG, "theme '%s' not saved", ui_theme_name(idx));
    }
}

static void host_set_brightness(int percent)
{
    char v[8];
    snprintf(v, sizeof(v), "%d", percent);
    settings_set_value("display.brightness", v);
}

static int host_get_brightness(void)
{
    settings_t cfg;
    settings_get(&cfg);
    return cfg.brightness;
}

static void host_get_location(char *out, size_t out_size)
{
    settings_t cfg;
    settings_get(&cfg);
    snprintf(out, out_size, "%s", cfg.weather_location);
}

static void host_select_place(const weather_place_t *place)
{
    weather_select(place);
}

static void host_spotify_control(ui_spotify_cmd_t cmd)
{
    static const spotify_cmd_t map[] = {
        [UI_SPOTIFY_PLAY_PAUSE] = SPOTIFY_CMD_PLAY_PAUSE,
        [UI_SPOTIFY_NEXT] = SPOTIFY_CMD_NEXT,
        [UI_SPOTIFY_PREVIOUS] = SPOTIFY_CMD_PREVIOUS,
    };
    if ((unsigned)cmd < sizeof(map) / sizeof(map[0]) && spotify_control(map[cmd]) != ESP_OK) {
        ESP_LOGW(TAG, "Spotify command ignored (not set up?)");
    }
}

/* The search runs in its own task because the HTTPS request blocks for seconds. */
typedef struct {
    char query[64];
    ui_search_result_t done;
} search_job_t;

static void search_task(void *arg)
{
    search_job_t *job = arg;
    weather_place_t *places = calloc(WEATHER_SEARCH_MAX, sizeof(*places));
    size_t n = 0;
    const esp_err_t err = places ? weather_search(job->query, places, WEATHER_SEARCH_MAX, &n) : ESP_ERR_NO_MEM;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "place search '%s' failed: %s", job->query, esp_err_to_name(err));
    }
    if (board_lvgl_lock(-1)) {
        job->done(err == ESP_OK, places, n);
        board_lvgl_unlock();
    }
    free(places);
    free(job);
    vTaskDelete(NULL);
}

static void host_search_places(const char *query, ui_search_result_t done)
{
    search_job_t *job = calloc(1, sizeof(*job));
    if (job) {
        snprintf(job->query, sizeof(job->query), "%s", query);
        job->done = done;
    }
    if (!job || xTaskCreate(search_task, "wx_search", 10240, job, 2, NULL) != pdPASS) {
        free(job);
        done(false, NULL, 0);           /* still on the LVGL task, so calling back directly is safe */
    }
}

static const ui_host_t s_host = {
    .set_theme = host_set_theme,
    .set_brightness = host_set_brightness,
    .get_brightness = host_get_brightness,
    .get_location = host_get_location,
    .search_places = host_search_places,
    .select_place = host_select_place,
    .spotify_control = host_spotify_control,
};

/* ---- Wi-Fi indicator, polled; runs inside the LVGL task ---- */

static void status_timer_cb(lv_timer_t *t)
{
    net_status_t st;
    net_get_status(&st);
    ui_update_status(st.connected, st.ssid);
}

void ui_bridge_start(void)
{
    if (!board_has_display()) {
        return;
    }
    if (ui_theme_count() != THEME_COUNT) {
        ESP_LOGE(TAG, "theme table (%d) and settings (%d) differ", ui_theme_count(), THEME_COUNT);
    }

    settings_t cfg;
    settings_get(&cfg);
    if (!board_lvgl_lock(-1)) {
        return;
    }
    ui_set_host(&s_host);
    ui_init(cfg.ui_theme);
    lv_timer_create(status_timer_cb, 2000, NULL);
    status_timer_cb(NULL);
    board_lvgl_unlock();

    esp_event_handler_register(DESK_DATA_EVENT, ESP_EVENT_ANY_ID, on_data_event, NULL);
    settings_add_listener("ui.", on_ui_setting, NULL);

    /* Modules may have fetched before the UI existed. */
    push_weather();
    push_news();
    push_mail();
    push_spotify();
    ESP_LOGI(TAG, "UI running, theme %s", ui_theme_name(ui_get_theme()));
}
