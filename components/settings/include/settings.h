#pragma once

/*
 * Settings: a registry of setting groups on top of NVS.
 *
 * The settings component knows no settings of its own. Each owner (the network code,
 * the display, every widget) keeps its values in its own struct and registers a group
 * that describes the struct's fields:
 *
 *     typedef struct { char user[64]; uint8_t count; } mail_cfg_t;
 *     static mail_cfg_t s_cfg;
 *     static const setting_def_t s_defs[] = {
 *         { .key = "mail.user", .label = "Gmail address", .type = SETTING_STR, .max = 63,
 *           .nvs_key = "mail_user", SETTING_FIELD(mail_cfg_t, user) },
 *         { .key = "mail.count", .label = "Messages", .type = SETTING_INT, .min = 1, .max = 10,
 *           .def_int = 5, .nvs_key = "mail_count", SETTING_FIELD(mail_cfg_t, count) },
 *     };
 *     static const settings_group_t s_group = SETTINGS_GROUP("mail", "Mail", s_cfg, s_defs);
 *     SETTINGS_REGISTER(s_group)
 *
 * The owner reads a consistent copy with settings_read(&s_group, &cfg). Everything else
 * (console, DESK.CFG import, the touch settings sheets) works on keys and text through
 * the generic functions below, so it needs no knowledge of the owner's struct.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SETTING_STR,    /* text; min/max = allowed length */
    SETTING_INT,    /* integer in [min, max] */
    SETTING_BOOL,   /* on/off */
    SETTING_ENUM,   /* one of enum_names, stored as its index */
} setting_type_t;

/** Flags of a setting. */
enum {
    SETTING_SECRET   = 1 << 0,  /* value is masked in listings and on the touch sheet */
    SETTING_HIDDEN   = 1 << 1,  /* not on the generated touch sheet (console and DESK.CFG only) */
    SETTING_REQUIRED = 1 << 2,  /* the touch sheet's Save needs a value (empty still means "off" elsewhere) */
};

/** One setting: its key, how it is shown and checked, and where it lives. */
typedef struct {
    const char *key;                    /* dotted name, e.g. "mail.user"; unique across all groups */
    const char *alias;                  /* a former key that still works (console, DESK.CFG), NULL = none */
    const char *label;                  /* short name on the touch sheet, NULL = key */
    const char *help;                   /* one line for the console listing */
    const char *hint;                   /* STR: placeholder text on the touch sheet */
    const char *unit;                   /* INT: shown after the value on the sheet, e.g. " min" */
    setting_type_t type;
    uint8_t flags;                      /* SETTING_SECRET | SETTING_HIDDEN | SETTING_REQUIRED */
    int32_t min;                        /* INT/ENUM: lowest value, STR: minimum length */
    int32_t max;                        /* INT/ENUM: highest value, STR: maximum length */
    int32_t step;                       /* INT: stepper increment on the sheet, 0 = 1 */
    const char *const *enum_names;      /* ENUM only, indexed by value */
    const char *def_str;                /* STR default, NULL = "" */
    int32_t def_int;                    /* INT/BOOL/ENUM default */
    const char *nvs_key;                /* at most 15 characters; keep it stable so stored values survive */
    uint16_t offset;                    /* of the field in the owner's struct (SETTING_FIELD) */
    uint16_t size;                      /* string buffer size, or integer width 1/2/4 */
} setting_def_t;

/** Field placement for a setting_def_t: SETTING_FIELD(mail_cfg_t, user). */
#define SETTING_FIELD(type_, field_) \
    .offset = offsetof(type_, field_), .size = sizeof(((type_ *)0)->field_)

/** A group of settings owned by one module, bound to its struct. */
typedef struct {
    const char *name;                   /* "mail"; also the DESK.CFG/console prefix of its keys, by convention */
    const char *title;                  /* "Mail", for listings */
    void *data;                         /* the owner's struct with the live values */
    size_t size;                        /* sizeof that struct */
    const setting_def_t *defs;
    size_t count;
} settings_group_t;

#define SETTINGS_GROUP(name_, title_, var_, defs_) \
    { .name = (name_), .title = (title_), .data = &(var_), .size = sizeof(var_), \
      .defs = (defs_), .count = sizeof(defs_) / sizeof((defs_)[0]) }

/**
 * Register a group from a constructor, before app_main/main runs. The owner's struct
 * gets its defaults at once, and the stored values when settings_init() runs.
 */
#define SETTINGS_REGISTER(group_) \
    static void __attribute__((constructor)) settings_register_##group_(void) { settings_register(&(group_)); }

/**
 * @brief Add a group. Safe in a constructor.
 *
 * The group's struct is filled with the defaults. After settings_init() the stored
 * values are loaded at once; before it, settings_init() loads them.
 *
 * @return ESP_OK, ESP_ERR_NO_MEM (table full), ESP_ERR_INVALID_ARG (bad group or duplicate key)
 */
esp_err_t settings_register(const settings_group_t *group);

/** Initialise NVS and load the stored values of every registered group. */
esp_err_t settings_init(void);

/** Consistent copy of a group's struct (thread-safe). `out` is group->size bytes. */
void settings_read(const settings_group_t *group, void *out);

/** Registered groups, in registration order. */
size_t settings_group_count(void);
const settings_group_t *settings_group_at(size_t index);
const settings_group_t *settings_group_find(const char *name);

/** Every registered setting, group by group. */
size_t settings_key_count(void);
const setting_def_t *settings_key_info(size_t index);

/** Description of a setting by key (or its alias), NULL if unknown. */
const setting_def_t *settings_find(const char *key);

/**
 * @brief Format the current value of a setting as text.
 * @param reveal_secret  false: secret values are shown as "(set)" / "(empty)"
 * @return ESP_OK, ESP_ERR_NOT_FOUND (unknown key), ESP_ERR_INVALID_SIZE (buffer too small)
 */
esp_err_t settings_get_value(const char *key, char *out, size_t out_len, bool reveal_secret);

/** Integer value of an INT/BOOL/ENUM setting, `fallback` if unknown or a string. */
int32_t settings_get_int(const char *key, int32_t fallback);

/** True when a STR setting is not empty (handy for secrets). */
bool settings_is_set(const char *key);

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

/* ------------------------------------------------------------ Listeners --- */

typedef void (*settings_listener_t)(const char *key, void *ctx);

/**
 * @brief Be told when settings change.
 *
 * The callback runs in the task that changed the setting, after the new value
 * is stored and the settings lock is released, so it may call settings_read().
 * Keep callbacks short.
 *
 * @param prefix  matches keys starting with it ("wifi." or a full key); "" matches all
 * @return ESP_OK, ESP_ERR_NO_MEM when the listener table is full
 */
esp_err_t settings_add_listener(const char *prefix, settings_listener_t cb, void *ctx);

#ifdef __cplusplus
}
#endif
