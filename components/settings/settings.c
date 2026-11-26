/*
 * Settings: a registry of groups on top of NVS (see settings.h).
 *
 * Each group points at its owner's struct; a setting is one row that says where its
 * field is (offset, size), how to check it and under which NVS key it is stored. The
 * generic get/set/unset work on those rows, so this file holds no settings of its own.
 */

#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "settings";
static const char *NS = "desk";

#define MAX_GROUPS    24
#define MAX_LISTENERS 16

typedef struct {
    const char *prefix;
    settings_listener_t cb;
    void *ctx;
} listener_t;

static const settings_group_t *s_groups[MAX_GROUPS];
static size_t s_group_count;
static bool s_ready;                    /* settings_init() done: NVS is usable */
static SemaphoreHandle_t s_lock;
static listener_t s_listeners[MAX_LISTENERS];
static size_t s_listener_count;

static void lock(void)
{
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
}

static void unlock(void)
{
    if (s_lock) {
        xSemaphoreGive(s_lock);
    }
}

/* ------------------------------------------------------------- Helpers --- */

static void *field_ptr(const settings_group_t *g, const setting_def_t *d)
{
    return (uint8_t *)g->data + d->offset;
}

static int32_t read_int(const settings_group_t *g, const setting_def_t *d)
{
    const uint8_t *p = field_ptr(g, d);
    switch (d->size) {
    case 1: return *p;
    case 2: { uint16_t v; memcpy(&v, p, sizeof(v)); return v; }
    default: { int32_t v; memcpy(&v, p, sizeof(v)); return v; }
    }
}

static void write_int(const settings_group_t *g, const setting_def_t *d, int32_t value)
{
    uint8_t *p = field_ptr(g, d);
    switch (d->size) {
    case 1: *p = (uint8_t)value; break;
    case 2: { uint16_t v = (uint16_t)value; memcpy(p, &v, sizeof(v)); break; }
    default: memcpy(p, &value, sizeof(value)); break;
    }
}

static bool in_range(const setting_def_t *d, int32_t v)
{
    return v >= d->min && v <= d->max;
}

static void set_default(const settings_group_t *g, const setting_def_t *d)
{
    if (d->type == SETTING_STR) {
        strlcpy(field_ptr(g, d), d->def_str ? d->def_str : "", d->size);
    } else {
        write_int(g, d, d->def_int);
    }
}

/* Find a setting and the group it belongs to. */
static const setting_def_t *find_def(const char *key, const settings_group_t **group)
{
    if (!key) {
        return NULL;
    }
    for (size_t gi = 0; gi < s_group_count; gi++) {
        const settings_group_t *g = s_groups[gi];
        for (size_t i = 0; i < g->count; i++) {
            if (strcmp(g->defs[i].key, key) == 0 || (g->defs[i].alias && strcmp(g->defs[i].alias, key) == 0)) {
                if (group) {
                    *group = g;
                }
                return &g->defs[i];
            }
        }
    }
    return NULL;
}

/* Parse text into an integer-like value (INT, BOOL, ENUM). */
static esp_err_t parse_int_value(const setting_def_t *d, const char *text, int32_t *out)
{
    if (d->type == SETTING_BOOL) {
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
    if (d->type == SETTING_ENUM) {
        for (int32_t i = d->min; i <= d->max; i++) {
            if (strcasecmp(text, d->enum_names[i]) == 0) {
                *out = i;
                return ESP_OK;
            }
        }
    }
    char *end = NULL;
    long v = strtol(text, &end, 10);
    if (end == text || *end != '\0' || v < d->min || v > d->max) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = (int32_t)v;
    return ESP_OK;
}

static esp_err_t format_value(const settings_group_t *g, const setting_def_t *d, char *out, size_t out_len,
                              bool reveal)
{
    int n;
    switch (d->type) {
    case SETTING_STR: {
        const char *s = field_ptr(g, d);
        if ((d->flags & SETTING_SECRET) && !reveal) {
            s = s[0] ? "(set)" : "(empty)";
        }
        n = snprintf(out, out_len, "%s", s);
        break;
    }
    case SETTING_BOOL:
        n = snprintf(out, out_len, "%s", read_int(g, d) ? "on" : "off");
        break;
    case SETTING_ENUM: {
        int32_t v = read_int(g, d);
        n = snprintf(out, out_len, "%s", in_range(d, v) ? d->enum_names[v] : "?");
        break;
    }
    default:
        n = snprintf(out, out_len, "%ld", (long)read_int(g, d));
        break;
    }
    return (n < 0 || (size_t)n >= out_len) ? ESP_ERR_INVALID_SIZE : ESP_OK;
}

/* ----------------------------------------------------------------- NVS --- */

static esp_err_t nvs_store(const settings_group_t *g, const setting_def_t *d)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "nvs_open");
    esp_err_t err;
    if (d->type == SETTING_STR) {
        err = nvs_set_str(h, d->nvs_key, field_ptr(g, d));
    } else if (d->size == 1) {
        err = nvs_set_u8(h, d->nvs_key, (uint8_t)read_int(g, d));
    } else if (d->size == 2) {
        err = nvs_set_u16(h, d->nvs_key, (uint16_t)read_int(g, d));
    } else {
        err = nvs_set_i32(h, d->nvs_key, read_int(g, d));
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

static void nvs_load(nvs_handle_t h, const settings_group_t *g, const setting_def_t *d)
{
    if (d->type == SETTING_STR) {
        char *dst = field_ptr(g, d);
        size_t len = d->size;
        if (nvs_get_str(h, d->nvs_key, dst, &len) != ESP_OK || (int32_t)strlen(dst) < d->min) {
            set_default(g, d);          /* missing, too long for the buffer, or invalid */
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
    if (err == ESP_OK && (d->type == SETTING_BOOL || in_range(d, v))) {
        write_int(g, d, d->type == SETTING_BOOL ? (v != 0) : v);
    }
}

static void load_group(const settings_group_t *g)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        return;                         /* nothing stored yet */
    }
    for (size_t i = 0; i < g->count; i++) {
        nvs_load(h, g, &g->defs[i]);
    }
    nvs_close(h);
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

/* ------------------------------------------------------------ Registry --- */

esp_err_t settings_register(const settings_group_t *g)
{
    /* No logging macros here: this may run in a constructor, before the log is ready. */
    if (!g || !g->name || !g->data || (g->count && !g->defs)) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    esp_err_t err = ESP_OK;
    if (s_group_count >= MAX_GROUPS) {
        err = ESP_ERR_NO_MEM;
    }
    for (size_t i = 0; err == ESP_OK && i < g->count; i++) {
        const setting_def_t *d = &g->defs[i];
        if (!d->key || !d->nvs_key || strlen(d->nvs_key) > 15 || find_def(d->key, NULL) ||
            (d->type == SETTING_STR && d->size < 1) || (d->type != SETTING_STR && d->size != 1 && d->size != 2 &&
                                                       d->size != 4)) {
            err = ESP_ERR_INVALID_ARG;
        }
    }
    if (err == ESP_OK) {
        for (size_t i = 0; i < g->count; i++) {
            set_default(g, &g->defs[i]);
        }
        if (s_ready) {
            load_group(g);
        }
        s_groups[s_group_count++] = g;
    }
    unlock();
    if (err != ESP_OK && s_ready) {
        ESP_LOGE(TAG, "group '%s' not registered: %s", g->name, esp_err_to_name(err));
    }
    return err;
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

    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    }

    lock();
    for (size_t i = 0; i < s_group_count; i++) {
        load_group(s_groups[i]);
    }
    s_ready = true;
    unlock();

    char names[160] = "";
    size_t k = 0;
    for (size_t i = 0; i < s_group_count && k < sizeof(names); i++) {
        k += (size_t)snprintf(names + k, sizeof(names) - k, "%s%s", i ? " " : "", s_groups[i]->name);
    }
    ESP_LOGI(TAG, "%u settings in %u groups: %s", (unsigned)settings_key_count(), (unsigned)s_group_count, names);
    return ESP_OK;
}

void settings_read(const settings_group_t *g, void *out)
{
    lock();
    memcpy(out, g->data, g->size);
    unlock();
}

size_t settings_group_count(void)
{
    return s_group_count;
}

const settings_group_t *settings_group_at(size_t index)
{
    return index < s_group_count ? s_groups[index] : NULL;
}

const settings_group_t *settings_group_find(const char *name)
{
    for (size_t i = 0; name && i < s_group_count; i++) {
        if (strcmp(s_groups[i]->name, name) == 0) {
            return s_groups[i];
        }
    }
    return NULL;
}

size_t settings_key_count(void)
{
    size_t n = 0;
    for (size_t i = 0; i < s_group_count; i++) {
        n += s_groups[i]->count;
    }
    return n;
}

const setting_def_t *settings_key_info(size_t index)
{
    for (size_t i = 0; i < s_group_count; i++) {
        if (index < s_groups[i]->count) {
            return &s_groups[i]->defs[index];
        }
        index -= s_groups[i]->count;
    }
    return NULL;
}

const setting_def_t *settings_find(const char *key)
{
    return find_def(key, NULL);
}

esp_err_t settings_get_value(const char *key, char *out, size_t out_len, bool reveal_secret)
{
    const settings_group_t *g = NULL;
    const setting_def_t *d = find_def(key, &g);
    if (!d) {
        return ESP_ERR_NOT_FOUND;
    }
    ESP_RETURN_ON_FALSE(out && out_len, ESP_ERR_INVALID_ARG, TAG, "get '%s'", key);
    lock();
    esp_err_t err = format_value(g, d, out, out_len, reveal_secret);
    unlock();
    return err;
}

int32_t settings_get_int(const char *key, int32_t fallback)
{
    const settings_group_t *g = NULL;
    const setting_def_t *d = find_def(key, &g);
    if (!d || d->type == SETTING_STR) {
        return fallback;
    }
    lock();
    int32_t v = read_int(g, d);
    unlock();
    return v;
}

bool settings_is_set(const char *key)
{
    const settings_group_t *g = NULL;
    const setting_def_t *d = find_def(key, &g);
    if (!d || d->type != SETTING_STR) {
        return false;
    }
    lock();
    bool set = ((const char *)field_ptr(g, d))[0] != '\0';
    unlock();
    return set;
}

esp_err_t settings_set_value(const char *key, const char *value)
{
    const settings_group_t *g = NULL;
    const setting_def_t *d = find_def(key, &g);
    if (!d) {
        return ESP_ERR_NOT_FOUND;
    }
    ESP_RETURN_ON_FALSE(value, ESP_ERR_INVALID_ARG, TAG, "no value");

    /* Validate first, then change the live field, store it, and roll back if storing fails. */
    int32_t v = 0;
    esp_err_t err = ESP_OK;
    if (d->type == SETTING_STR) {
        const size_t len = strlen(value);
        if ((int32_t)len < d->min || (int32_t)len > d->max || len >= d->size) {
            err = ESP_ERR_INVALID_ARG;
        }
    } else {
        err = parse_int_value(d, value, &v);
    }
    if (err != ESP_OK) {
        return err;
    }

    lock();
    uint8_t old[d->size];
    memcpy(old, field_ptr(g, d), d->size);
    if (d->type == SETTING_STR) {
        strlcpy(field_ptr(g, d), value, d->size);
    } else {
        write_int(g, d, v);
    }
    err = s_ready ? nvs_store(g, d) : ESP_ERR_INVALID_STATE;
    if (err != ESP_OK) {
        memcpy(field_ptr(g, d), old, d->size);
    }
    unlock();

    if (err == ESP_OK) {
        notify(d->key);
    }
    return err;
}

esp_err_t settings_unset(const char *key)
{
    const settings_group_t *g = NULL;
    const setting_def_t *d = find_def(key, &g);
    if (!d) {
        return ESP_ERR_NOT_FOUND;
    }
    lock();
    set_default(g, d);
    esp_err_t err = ESP_OK;
    nvs_handle_t h;
    if (s_ready && nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        err = nvs_erase_key(h, d->nvs_key);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            err = ESP_OK;
        }
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    unlock();

    if (err == ESP_OK) {
        notify(d->key);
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
    lock();
    for (size_t gi = 0; gi < s_group_count; gi++) {
        for (size_t i = 0; i < s_groups[gi]->count; i++) {
            set_default(s_groups[gi], &s_groups[gi]->defs[i]);
        }
    }
    unlock();
    return err;
}
