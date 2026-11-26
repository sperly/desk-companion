#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SETTINGS_SSID_MAX  33   /* 32 + NUL */
#define SETTINGS_PASS_MAX  65   /* 64 + NUL */
#define SETTINGS_TZ_MAX    64
#define SETTINGS_HOST_MAX  64

/** Notification sound ids. Names live in settings.c (settings_sound_name). */
typedef enum {
    SOUND_CHIME = 0,
    SOUND_DING_DONG,
    SOUND_BEEP,
    SOUND_ARPEGGIO,
    SOUND_BELL,
    SOUND_COUNT
} sound_id_t;

/** UI themes. The order must match the theme table in components/ui/ui_theme.c. */
typedef enum {
    THEME_MIDNIGHT = 0,
    THEME_DAYLIGHT,
    THEME_AMBER,
    THEME_AURORA,
    THEME_PAPER,
    THEME_CLOCKWORK,
    THEME_MATRIX,
    THEME_COUNT
} theme_id_t;

/** Weather units. Names live in settings.c. */
typedef enum {
    UNITS_METRIC = 0,       /* degC, m/s */
    UNITS_IMPERIAL,         /* degF, mph */
    UNITS_COUNT
} weather_units_t;

#define SETTINGS_LOCATION_MAX 48
#define SETTINGS_COORDS_MAX   72
#define SETTINGS_FEEDS_MAX    384
#define SETTINGS_MAIL_USER_MAX 64
#define SETTINGS_MAIL_PASS_MAX 64
#define SETTINGS_SPOTIFY_ID_MAX    40
#define SETTINGS_SPOTIFY_TOKEN_MAX 256

/**
 * The typed, in-memory view of all settings. Read it with settings_get().
 * Change values only through settings_set_value() so they are validated,
 * persisted and announced to listeners.
 */
typedef struct {
    /* Network */
    char wifi_ssid[SETTINGS_SSID_MAX];
    char wifi_pass[SETTINGS_PASS_MAX];
    char timezone[SETTINGS_TZ_MAX];     /* POSIX TZ string */
    char ntp_server[SETTINGS_HOST_MAX];

    /* Display */
    uint8_t brightness;                 /* 0-100 % */
    uint8_t ui_theme;                   /* theme_id_t */

    /* Mail notification sound */
    bool    mail_sound_enabled;
    uint8_t mail_sound_id;              /* sound_id_t */
    uint8_t mail_sound_volume;          /* 0-100 % */

    /* Weather */
    char     weather_location[SETTINGS_LOCATION_MAX];   /* city name, geocoded by Open-Meteo */
    char     weather_country[3];                        /* ISO 3166 alpha-2 filter, "" = worldwide */
    char     weather_coords[SETTINGS_COORDS_MAX];       /* "lat,lon,label" set by a place pick, "" = look up by name */
    uint8_t  weather_units;                              /* weather_units_t */
    uint16_t weather_refresh_min;

    /* Gmail (IMAP with an app password) */
    char     mail_user[SETTINGS_MAIL_USER_MAX];          /* full address, empty = widget off */
    char     mail_pass[SETTINGS_MAIL_PASS_MAX];          /* Google app password */
    uint8_t  mail_count;                                 /* latest unread messages to list */
    uint16_t mail_refresh_min;

    /* News */
    char     news_feeds[SETTINGS_FEEDS_MAX];             /* RSS/Atom URLs separated by spaces */
    uint8_t  news_count;                                 /* headlines per feed */
    uint16_t news_refresh_min;

    /* Spotify (PKCE: no client secret on the device) */
    char     spotify_client_id[SETTINGS_SPOTIFY_ID_MAX];       /* empty = Spotify off */
    char     spotify_refresh_token[SETTINGS_SPOTIFY_TOKEN_MAX]; /* from tools/spotify_login.py */
    uint16_t spotify_poll_s;                                    /* now playing poll interval */
} settings_t;

/* ------------------------------------------------------------ Registry --- */

typedef enum {
    SETTING_STR,    /* text; min/max = allowed length */
    SETTING_INT,    /* integer in [min, max] */
    SETTING_BOOL,   /* on/off */
    SETTING_ENUM,   /* one of enum_names, stored as its index */
} setting_type_t;

/** Public description of one setting. */
typedef struct {
    const char *key;                    /* dotted name, e.g. "sound.mail.volume" */
    const char *help;
    setting_type_t type;
    int32_t min;                        /* INT/ENUM: lowest value, STR: minimum length */
    int32_t max;                        /* INT/ENUM: highest value, STR: maximum length */
    bool secret;                        /* value is masked in listings */
    const char *const *enum_names;      /* ENUM only, indexed by value */
} setting_info_t;

/** Load settings from NVS (initialises NVS itself). Missing/invalid values get defaults. */
esp_err_t settings_init(void);

/** Copy of the current settings (thread-safe). */
void settings_get(settings_t *out);

/** Number of registered settings. */
size_t settings_key_count(void);

/** Description of the setting at index (0 .. count-1), NULL if out of range. */
const setting_info_t *settings_key_info(size_t index);

/** Description of a setting by key, NULL if unknown. */
const setting_info_t *settings_find(const char *key);

/**
 * @brief Format the current value of a setting as text.
 * @param reveal_secret  false: secret values are shown as "(set)" / "(empty)"
 * @return ESP_OK, ESP_ERR_NOT_FOUND (unknown key), ESP_ERR_INVALID_SIZE (buffer too small)
 */
esp_err_t settings_get_value(const char *key, char *out, size_t out_len, bool reveal_secret);

/**
 * @brief Validate, apply and persist a new value given as text.
 *
 * Booleans accept on/off, true/false, yes/no, 1/0. Enums accept the name or the number.
 * Listeners are called after the change is stored.
 *
 * @return ESP_OK, ESP_ERR_NOT_FOUND (unknown key), ESP_ERR_INVALID_ARG (rejected value)
 */
esp_err_t settings_set_value(const char *key, const char *value);

/** Reset one setting to its default and remove it from NVS. Listeners are called. */
esp_err_t settings_unset(const char *key);

/** Erase all stored settings and reload the defaults. Listeners are not called. */
esp_err_t settings_factory_reset(void);

/** Name of a notification sound, "?" if the id is invalid. */
const char *settings_sound_name(sound_id_t id);

/* ------------------------------------------------------------ Listeners --- */

typedef void (*settings_listener_t)(const char *key, void *ctx);

/**
 * @brief Be told when settings change.
 *
 * The callback runs in the task that changed the setting, after the new value
 * is stored and the settings lock is released, so it may call settings_get().
 * Keep callbacks short.
 *
 * @param prefix  matches keys starting with it ("wifi." or a full key); "" matches all
 * @return ESP_OK, ESP_ERR_NO_MEM when the listener table is full
 */
esp_err_t settings_add_listener(const char *prefix, settings_listener_t cb, void *ctx);

#ifdef __cplusplus
}
#endif
