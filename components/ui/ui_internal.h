#pragma once

#include "lvgl.h"
#include "ui.h"

/* ------------------------------------------------------------------ Fonts --- */

/* Serif has no light weight; UI_LIGHT falls back to regular there. */
typedef enum { UI_SANS, UI_MONO, UI_SERIF } ui_family_t;
typedef enum { UI_LIGHT, UI_REGULAR, UI_BOLD } ui_weight_t;

/** Text font at a pixel size (created on first use and cached). */
const lv_font_t *ui_font(ui_family_t family, ui_weight_t weight, int px);
/** Icon fonts. Glyphs are addressed by the codepoints in ui_icons.h. */
const lv_font_t *ui_icon_font(bool weather, int px);

/* ------------------------------------------------------------------ Theme --- */

typedef enum { UI_BG_FLAT, UI_BG_VERTICAL, UI_BG_HORIZONTAL } ui_bg_mode_t;

typedef struct {
    const char *name;
    const char *description;

    ui_family_t family;         /* text font family */
    ui_family_t digits;         /* font family of the flip clock */
    bool        dark;

    /* background */
    ui_bg_mode_t bg_mode;
    uint32_t     bg;
    uint32_t     bg2;           /* gradient end */

    /* cards */
    uint32_t card;
    uint8_t  card_opa;          /* 0-255 */
    uint32_t card_border;
    uint8_t  card_border_opa;
    uint8_t  card_border_w;
    uint8_t  card_radius;
    uint8_t  shadow_w;          /* 0 = none */
    uint32_t shadow_color;
    uint8_t  shadow_opa;

    /* text */
    uint32_t text;
    uint32_t muted;
    uint32_t accent;
    uint32_t accent2;
    uint32_t on_accent;         /* text on accent-coloured fills */
    uint32_t divider;

    /* flip clock */
    uint32_t flap;
    uint32_t flap_text;
    uint32_t flap_split;
    uint8_t  flap_radius;
    uint8_t  flap_split_w;
} ui_theme_t;

const ui_theme_t *ui_theme_current(void);
const ui_theme_t *ui_theme_at(int idx);         /* NULL if out of range */

/** All shared styles. Widgets only reference these; a theme switch rewrites them. */
typedef struct {
    lv_style_t screen, card;
    lv_style_t title_big, heading, text, text_strong, text_muted, small_muted, small_strong, accent_text;
    lv_style_t clock_date, big_temp, temp_unit, temp_small;
    lv_style_t icon_ui_s, icon_ui_m, icon_ui_l, icon_muted_s, icon_wx_xl, icon_wx_m, icon_wx_s;
    lv_style_t flap, flap_top, flap_bottom, flap_digit, flap_split, flap_pin, colon;
    lv_style_t divider, badge, badge_text;
    lv_style_t dot, dot_on;
    lv_style_t bar_bg, bar_ind;
    lv_style_t btn, btn_primary, btn_primary_icon, btn_icon;
    lv_style_t art, art_icon;
} ui_styles_t;

extern ui_styles_t g_st;

void ui_theme_init(int idx);
void ui_theme_apply(int idx);

/* ---------------------------------------------------------------- Widgets --- */

typedef struct {
    lv_obj_t *(*create)(lv_obj_t *parent);
    const char *name;
    uint8_t     weight;     /* share of the page width */
} ui_widget_def_t;

lv_obj_t *ui_clock_create(lv_obj_t *parent);
lv_obj_t *ui_weather_create(lv_obj_t *parent);
lv_obj_t *ui_mail_create(lv_obj_t *parent);
lv_obj_t *ui_spotify_create(lv_obj_t *parent);
void      ui_spotify_tick(void);        /* once a second: moves the progress bar between polls */
lv_obj_t *ui_news_create(lv_obj_t *parent);

/* Settings sheets (ui_settings.c) */
lv_obj_t *ui_settings_button_create(lv_obj_t *parent);  /* gear button for the status strip */
void      ui_settings_init(lv_obj_t *screen);           /* builds the hidden sheets */
void      ui_settings_refresh(void);                    /* re-reads theme, brightness and place */
void      ui_send_spotify_cmd(ui_spotify_cmd_t cmd);    /* Spotify card buttons -> host */

/* Common card helpers */
lv_obj_t *ui_card_create(lv_obj_t *parent);
lv_obj_t *ui_label(lv_obj_t *parent, const lv_style_t *style, const char *text);
lv_obj_t *ui_icon(lv_obj_t *parent, const lv_style_t *style, bool weather, uint32_t codepoint);
void      ui_icon_set(lv_obj_t *icon, uint32_t codepoint);
lv_obj_t *ui_row(lv_obj_t *parent);     /* transparent flex row */
lv_obj_t *ui_col(lv_obj_t *parent);     /* transparent flex column */

void ui_clock_tick(void);               /* refresh from the system time */
void ui_format_time(time_t t, char *out, size_t n);      /* "08:15" today, "Wed 08:15"/"Nov 24" otherwise */
const char *ui_weekday_short(int wday);

/** Name of the widgets on a page (used by the page builder). */
extern const ui_widget_def_t UI_WIDGETS[];
