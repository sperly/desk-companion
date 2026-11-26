/*
 * Settings: a small registry on top of NVS.
 *
 * Every setting is one row in s_defs (key, type, range, storage in settings_t,
 * NVS key). Generic get/set/unset work on that table, so adding a setting later
 * means adding a field to settings_t, a default, and one table row.
 */

#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "sdkconfig.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "settings";
static const char *NS = "desk";

#define MAX_LISTENERS 8

typedef struct {
    setting_info_t info;
    const char *nvs_key;     /* max 15 characters */
    size_t offset;           /* of the field in settings_t */
    size_t size;             /* sizeof the field (string buffer size, or integer width 1/2/4) */
} setting_def_t;

typedef struct {
    const char *prefix;
    settings_listener_t cb;
    void *ctx;
} listener_t;

static settings_t s_cfg;
static settings_t s_defaults;
static SemaphoreHandle_t s_lock;
static listener_t s_listeners[MAX_LISTENERS];
static size_t s_listener_count;

static const char *const s_sound_names[SOUND_COUNT] = {
    [SOUND_CHIME]     = "chime",
    [SOUND_DING_DONG] = "ding-dong",
    [SOUND_BEEP]      = "beep",
    [SOUND_ARPEGGIO]  = "arpeggio",
    [SOUND_BELL]      = "bell",
};

static const char *const s_theme_names[THEME_COUNT] = {
    "midnight", "daylight", "amber", "aurora", "paper", "clockwork", "matrix",
};

static const char *const s_units_names[UNITS_COUNT] = {
    [UNITS_METRIC]   = "metric",
    [UNITS_IMPERIAL] = "imperial",
};

const char *settings_sound_name(sound_id_t id)
{
    return id < SOUND_COUNT ? s_sound_names[id] : "?";
}

#define FIELD(f) offsetof(settings_t, f), sizeof(((settings_t *)0)->f)

/* NVS keys of existing settings are kept stable so stored values survive updates. */
static const setting_def_t s_defs[] = {
    { { "wifi.ssid", "Wi-Fi network name", SETTING_STR, 0, SETTINGS_SSID_MAX - 1, false, NULL },
      "wifi_ssid", FIELD(wifi_ssid) },
    { { "wifi.pass", "Wi-Fi password (empty = open network)", SETTING_STR, 0, SETTINGS_PASS_MAX - 1, true, NULL },
      "wifi_pass", FIELD(wifi_pass) },
    { { "time.tz", "POSIX timezone, e.g. CET-1CEST,M3.5.0,M10.5.0/3", SETTING_STR, 1, SETTINGS_TZ_MAX - 1, false, NULL },
      "tz", FIELD(timezone) },
    { { "time.ntp", "NTP server host name or address", SETTING_STR, 1, SETTINGS_HOST_MAX - 1, false, NULL },
      "ntp", FIELD(ntp_server) },
    { { "display.brightness", "Backlight level in percent", SETTING_INT, 0, 100, false, NULL },
      "bright", FIELD(brightness) },
    { { "ui.theme", "Look of the whole interface", SETTING_ENUM, 0, THEME_COUNT - 1, false, s_theme_names },
      "ui_theme", FIELD(ui_theme) },
    { { "sound.mail.enabled", "Play a sound for new mail", SETTING_BOOL, 0, 1, false, NULL },
      "snd_en", FIELD(mail_sound_enabled) },
    { { "sound.mail.id", "Mail notification sound", SETTING_ENUM, 0, SOUND_COUNT - 1, false, s_sound_names },
      "snd_id", FIELD(mail_sound_id) },
    { { "sound.mail.volume", "Mail notification volume in percent", SETTING_INT, 0, 100, false, NULL },
      "snd_vol", FIELD(mail_sound_volume) },
    { { "weather.location", "City name, e.g. Stockholm", SETTING_STR, 1, SETTINGS_LOCATION_MAX - 1, false, NULL },
      "wx_loc", FIELD(weather_location) },
    { { "weather.country", "Country filter for place search, 2-letter code e.g. SE (empty = worldwide)", SETTING_STR, 0, 2,
        false, NULL },
      "wx_country", FIELD(weather_country) },
    { { "weather.coords", "Exact position of the picked place (set by 'weather pick')", SETTING_STR, 0,
        SETTINGS_COORDS_MAX - 1, false, NULL },
      "wx_coords", FIELD(weather_coords) },
    { { "weather.units", "Temperature and wind units", SETTING_ENUM, 0, UNITS_COUNT - 1, false, s_units_names },
      "wx_units", FIELD(weather_units) },
    { { "weather.refresh_min", "Weather refresh interval in minutes", SETTING_INT, 5, 240, false, NULL },
      "wx_refresh", FIELD(weather_refresh_min) },
    { { "mail.user", "Gmail address (empty = mail widget off)", SETTING_STR, 0, SETTINGS_MAIL_USER_MAX - 1, false, NULL },
      "mail_user", FIELD(mail_user) },
    { { "mail.pass", "Gmail app password (16 characters, spaces are ignored)", SETTING_STR, 0,
        SETTINGS_MAIL_PASS_MAX - 1, true, NULL },
      "mail_pass", FIELD(mail_pass) },
    { { "mail.count", "Unread messages to list", SETTING_INT, 1, 10, false, NULL },
      "mail_count", FIELD(mail_count) },
    { { "mail.refresh_min", "Mail check interval in minutes", SETTING_INT, 1, 59, false, NULL },
      "mail_refresh", FIELD(mail_refresh_min) },
    { { "news.feeds", "RSS/Atom feed URLs separated by spaces (empty = no news)", SETTING_STR, 0,
        SETTINGS_FEEDS_MAX - 1, false, NULL },
      "news_feeds", FIELD(news_feeds) },
    { { "news.count", "Headlines per feed", SETTING_INT, 1, 20, false, NULL },
      "news_count", FIELD(news_count) },
    { { "news.refresh_min", "News refresh interval in minutes", SETTING_INT, 1, 240, false, NULL },
      "news_refresh", FIELD(news_refresh_min) },
    { { "spotify.client_id", "Spotify app Client ID (empty = Spotify off)", SETTING_STR, 0,
        SETTINGS_SPOTIFY_ID_MAX - 1, false, NULL },
      "spotify_client", FIELD(spotify_client_id) },
    { { "spotify.refresh_token", "Spotify refresh token from tools/spotify_login.py", SETTING_STR, 0,
        SETTINGS_SPOTIFY_TOKEN_MAX - 1, true, NULL },
      "spotify_token", FIELD(spotify_refresh_token) },
    { { "spotify.poll_s", "Now playing poll interval in seconds", SETTING_INT, 1, 599, false, NULL },
      "spotify_poll", FIELD(spotify_poll_s) },
};
#define DEF_COUNT (sizeof(s_defs) / sizeof(s_defs[0]))

/* ------------------------------------------------------------- Helpers --- */

static void build_defaults(settings_t *c)
{
    memset(c, 0, sizeof(*c));
    strlcpy(c->wifi_ssid, CONFIG_DESK_DEFAULT_WIFI_SSID, sizeof(c->wifi_ssid));
    strlcpy(c->wifi_pass, CONFIG_DESK_DEFAULT_WIFI_PASS, sizeof(c->wifi_pass));
    strlcpy(c->timezone, CONFIG_DESK_DEFAULT_TIMEZONE, sizeof(c->timezone));
    strlcpy(c->ntp_server, CONFIG_DESK_DEFAULT_NTP_SERVER, sizeof(c->ntp_server));
    c->brightness = CONFIG_DESK_DEFAULT_BRIGHTNESS;
    c->ui_theme = THEME_MIDNIGHT;
    c->mail_sound_enabled = true;
    c->mail_sound_id = SOUND_CHIME;
    c->mail_sound_volume = CONFIG_DESK_DEFAULT_MAIL_SOUND_VOLUME;

    strlcpy(c->weather_location, "Stockholm", sizeof(c->weather_location));
    strlcpy(c->weather_country, "SE", sizeof(c->weather_country));
    c->weather_units = UNITS_METRIC;
    c->weather_refresh_min = 15;

    c->mail_count = 5;
    c->mail_refresh_min = 5;

    strlcpy(c->news_feeds, "https://news.google.com/rss?hl=sv&gl=SE&ceid=SE:sv", sizeof(c->news_feeds));
    c->news_count = 10;
    c->news_refresh_min = 15;

    c->spotify_poll_s = 5;
}

static const setting_def_t *find_def(const char *key)
{
    if (!key) {
        return NULL;
    }
    for (size_t i = 0; i < DEF_COUNT; i++) {
        if (strcmp(s_defs[i].info.key, key) == 0) {
            return &s_defs[i];
        }
    }
    return NULL;
}

static int32_t read_int(const setting_def_t *d, const settings_t *c)
{
    const uint8_t *p = (const uint8_t *)c + d->offset;
    switch (d->size) {
    case 1: return *p;
    case 2: { uint16_t v; memcpy(&v, p, sizeof(v)); return v; }
    default: { int32_t v; memcpy(&v, p, sizeof(v)); return v; }
    }
}

static void write_int(const setting_def_t *d, settings_t *c, int32_t value)
{
    uint8_t *p = (uint8_t *)c + d->offset;
    switch (d->size) {
    case 1: *p = (uint8_t)value; break;
    case 2: { uint16_t v = (uint16_t)value; memcpy(p, &v, sizeof(v)); break; }
    default: memcpy(p, &value, sizeof(value)); break;
    }
}

static char *str_field(const setting_def_t *d, settings_t *c)
{
    return (char *)c + d->offset;
}

static const char *str_field_const(const setting_def_t *d, const settings_t *c)
{
    return (const char *)c + d->offset;
}

static bool in_range(const setting_def_t *d, int32_t v)
{
    return v >= d->info.min && v <= d->info.max;
}

/* Parse text into an integer-like value (INT, BOOL, ENUM). */
static esp_err_t parse_int_value(const setting_def_t *d, const char *text, int32_t *out)
{
    if (d->info.type == SETTING_BOOL) {
        static const char *const yes[] = { "on", "true", "yes", "1" };
        static const char *const no[] = { "off", "false", "no", "0" };
        for (size_t i = 0; i < 4; i++) {
            if (strcasecmp(text, yes[i]) == 0) {
                *out = 1;
                return ESP_OK;
            }
            if (strcasecmp(text, no[i]) == 0) {
                *out = 0;
                return ESP_OK;
            }
        }
        return ESP_ERR_INVALID_ARG;
    }
    if (d->info.type == SETTING_ENUM) {
        for (int32_t i = d->info.min; i <= d->info.max; i++) {
            if (strcasecmp(text, d->info.enum_names[i]) == 0) {
                *out = i;
                return ESP_OK;
            }
        }
    }
    char *end = NULL;
    long v = strtol(text, &end, 10);
    if (end == text || *end != '\0' || v < d->info.min || v > d->info.max) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = (int32_t)v;
    return ESP_OK;
}

static esp_err_t format_value(const setting_def_t *d, const settings_t *c, char *out, size_t out_len, bool reveal)
{
    int n;
    switch (d->info.type) {
    case SETTING_STR: {
        const char *s = str_field_const(d, c);
        if (d->info.secret && !reveal) {
            s = s[0] ? "(set)" : "(empty)";
        }
        n = snprintf(out, out_len, "%s", s);
        break;
    }
    case SETTING_BOOL:
        n = snprintf(out, out_len, "%s", read_int(d, c) ? "on" : "off");
        break;
    case SETTING_ENUM: {
        int32_t v = read_int(d, c);
        n = snprintf(out, out_len, "%s", in_range(d, v) ? d->info.enum_names[v] : "?");
        break;
    }
    default:
        n = snprintf(out, out_len, "%ld", (long)read_int(d, c));
        break;
    }
    return (n < 0 || (size_t)n >= out_len) ? ESP_ERR_INVALID_SIZE : ESP_OK;
}

/* ----------------------------------------------------------------- NVS --- */

static esp_err_t nvs_store(const setting_def_t *d, const settings_t *c)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "nvs_open");
    esp_err_t err;
    if (d->info.type == SETTING_STR) {
        err = nvs_set_str(h, d->nvs_key, str_field_const(d, c));
    } else if (d->size == 1) {
        err = nvs_set_u8(h, d->nvs_key, (uint8_t)read_int(d, c));
    } else if (d->size == 2) {
        err = nvs_set_u16(h, d->nvs_key, (uint16_t)read_int(d, c));
    } else {
        err = nvs_set_i32(h, d->nvs_key, read_int(d, c));
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

static void nvs_load(nvs_handle_t h, const setting_def_t *d, settings_t *c)
{
    if (d->info.type == SETTING_STR) {
        char *dst = str_field(d, c);
        size_t len = d->size;
        if (nvs_get_str(h, d->nvs_key, dst, &len) == ESP_OK) {
            if ((int32_t)strlen(dst) < d->info.min) {            /* stored value invalid: back to default */
                strlcpy(dst, str_field_const(d, &s_defaults), d->size);
            }
        }
        return;
    }
    int32_t v;
    esp_err_t err;
    if (d->size == 1) {
        uint8_t x;
        err = nvs_get_u8(h, d->nvs_key, &x);
        v = x;
    } else if (d->size == 2) {
        uint16_t x;
        err = nvs_get_u16(h, d->nvs_key, &x);
        v = x;
    } else {
        err = nvs_get_i32(h, d->nvs_key, &v);
    }
    if (err == ESP_OK && (d->info.type == SETTING_BOOL ? true : in_range(d, v))) {
        write_int(d, c, d->info.type == SETTING_BOOL ? (v != 0) : v);
    }
}

/* ----------------------------------------------------------- Listeners --- */

esp_err_t settings_add_listener(const char *prefix, settings_listener_t cb, void *ctx)
{
    ESP_RETURN_ON_FALSE(prefix && cb, ESP_ERR_INVALID_ARG, TAG, "bad listener");
    ESP_RETURN_ON_FALSE(s_listener_count < MAX_LISTENERS, ESP_ERR_NO_MEM, TAG, "listener table full");
    s_listeners[s_listener_count++] = (listener_t){ .prefix = prefix, .cb = cb, .ctx = ctx };
    return ESP_OK;
}

static void notify(const char *key)
{
    for (size_t i = 0; i < s_listener_count; i++) {
        if (strncmp(key, s_listeners[i].prefix, strlen(s_listeners[i].prefix)) == 0) {
            s_listeners[i].cb(key, s_listeners[i].ctx);
        }
    }
}

/* ----------------------------------------------------------------- API --- */

esp_err_t settings_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), TAG, "NVS erase failed");
        err = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(err, TAG, "NVS init failed");

    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");

    build_defaults(&s_defaults);
    s_cfg = s_defaults;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        for (size_t i = 0; i < DEF_COUNT; i++) {
            nvs_load(h, &s_defs[i], &s_cfg);
        }
        nvs_close(h);
    }
    ESP_LOGI(TAG, "%u settings loaded: ssid='%s' tz='%s' brightness=%u sound=%s/%s/%u%%", (unsigned)DEF_COUNT,
             s_cfg.wifi_ssid, s_cfg.timezone, s_cfg.brightness, s_cfg.mail_sound_enabled ? "on" : "off",
             settings_sound_name((sound_id_t)s_cfg.mail_sound_id), s_cfg.mail_sound_volume);
    return ESP_OK;
}

void settings_get(settings_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_cfg;
    xSemaphoreGive(s_lock);
}

size_t settings_key_count(void)
{
    return DEF_COUNT;
}

const setting_info_t *settings_key_info(size_t index)
{
    return index < DEF_COUNT ? &s_defs[index].info : NULL;
}

const setting_info_t *settings_find(const char *key)
{
    const setting_def_t *d = find_def(key);
    return d ? &d->info : NULL;
}

esp_err_t settings_get_value(const char *key, char *out, size_t out_len, bool reveal_secret)
{
    const setting_def_t *d = find_def(key);
    ESP_RETURN_ON_FALSE(d && out && out_len, d ? ESP_ERR_INVALID_ARG : ESP_ERR_NOT_FOUND, TAG, "get '%s'",
                        key ? key : "(null)");
    settings_t snap;
    settings_get(&snap);
    return format_value(d, &snap, out, out_len, reveal_secret);
}

esp_err_t settings_set_value(const char *key, const char *value)
{
    const setting_def_t *d = find_def(key);
    if (!d) {
        return ESP_ERR_NOT_FOUND;
    }
    ESP_RETURN_ON_FALSE(value, ESP_ERR_INVALID_ARG, TAG, "no value");

    xSemaphoreTake(s_lock, portMAX_DELAY);
    settings_t next = s_cfg;
    esp_err_t err = ESP_OK;
    if (d->info.type == SETTING_STR) {
        const size_t len = strlen(value);
        if ((int32_t)len < d->info.min || len >= d->size) {
            err = ESP_ERR_INVALID_ARG;
        } else {
            memcpy(str_field(d, &next), value, len + 1);
        }
    } else {
        int32_t v;
        err = parse_int_value(d, value, &v);
        if (err == ESP_OK) {
            write_int(d, &next, v);
        }
    }
    if (err == ESP_OK) {
        err = nvs_store(d, &next);
    }
    if (err == ESP_OK) {
        s_cfg = next;
    }
    xSemaphoreGive(s_lock);

    if (err == ESP_OK) {
        notify(d->info.key);
    }
    return err;
}

esp_err_t settings_unset(const char *key)
{
    const setting_def_t *d = find_def(key);
    if (!d) {
        return ESP_ERR_NOT_FOUND;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (d->info.type == SETTING_STR) {
        strlcpy(str_field(d, &s_cfg), str_field_const(d, &s_defaults), d->size);
    } else {
        write_int(d, &s_cfg, read_int(d, &s_defaults));
    }
    esp_err_t err = ESP_OK;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        err = nvs_erase_key(h, d->nvs_key);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            err = ESP_OK;
        }
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    xSemaphoreGive(s_lock);

    if (err == ESP_OK) {
        notify(d->info.key);
    }
    return err;
}

esp_err_t settings_factory_reset(void)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "nvs_open");
    esp_err_t err = nvs_erase_all(h);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_cfg = s_defaults;
    xSemaphoreGive(s_lock);
    return err;
}
