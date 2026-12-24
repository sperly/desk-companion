#pragma once

/*
 * Widget API: everything a dashboard widget needs from the core.
 *
 * A widget is a folder under widgets/ that holds all of its code: the card, the
 * service that fetches its data, its settings, its settings sheet, its console
 * commands and mock data for the screenshots. It describes itself with a ui_widget_t
 * and registers it with UI_WIDGET_REGISTER (see widgets/README.md for a walkthrough):
 *
 *     static const ui_widget_t s_widget = {
 *         .name = "clock", .title = "Clock", .description = "Flip clock with the date",
 *         .order = 10, .weight = 36, .min_w = 620,
 *         .create = clock_create, .tick = clock_tick,
 *     };
 *     UI_WIDGET_REGISTER(s_widget)
 *
 * Topics every widget gets: "theme" (const ui_theme_t *) after a theme switch, for
 * widgets that keep styles of their own (fonts at other sizes, colours), and "time"
 * (see ui_time()).
 *
 * Card functions (create, update, tick) run on the LVGL task with the lock held and
 * must never block. A widget's own service task hands data to its card with
 * ui_lock() + ui_publish() + ui_unlock().
 *
 * Look: build cards from the shared styles in g_st (a theme switch restyles them all)
 * and the helpers below.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"
#include "lvgl.h"
#include "ui_icons.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ----------------------------------------------------------- Settings page --- */

/*
 * A card on the Settings screen and the sheet behind it. By default the sheet is built
 * from the settings group: a text field per STR setting and a - / + stepper per
 * INT/ENUM/BOOL setting (settings marked SETTING_HIDDEN are left out), Save, and the
 * optional buttons below. A widget with needs of its own sets open() instead.
 */
typedef struct ui_settings_page {
    const char *group;              /* settings group of the generated sheet, e.g. "mail" */
    const char *title;              /* card and sheet heading, e.g. "MAIL" */
    const char *help;               /* wrapped text under the fields, NULL = none */
    const char *info_label;         /* a read-only line on the sheet: its caption ... */
    void (*info)(char *out, size_t n);  /* ... and its text, e.g. "Signed in". Optional. */

    /* The card: big line, and true when set up (the button then says "Change"). */
    bool (*summary)(char *value, size_t n);
    /* One line on how it is doing ("Connected, 3 unread"), on the card and the sheet. Optional. */
    void (*status)(char *out, size_t n);
    const char *button;             /* card button text when set up, NULL = "Change" */
    const char *button_new;         /* card button text when not set up, NULL = "Set up" */

    /* Save on the generated sheet. check() may refuse a value with a message. Optional. */
    const char *(*check)(const char *key, const char *value);
    const char *(*saved)(void);     /* message after saving, NULL = "Saved." */
    bool sd_import;                 /* an "Import from SD card" button (DESK.CFG) */
    const char *clear_label;        /* a button that resets clear_keys, e.g. "Remove account" */
    const char *const *clear_keys;  /* NULL-terminated */
    const char *cleared;            /* message after clearing */

    /* Pictures instead of names for an ENUM setting on the generated sheet: its choices
     * become a row of tiles. Called with layer NULL to ask whether `key` is drawn
     * (return true); otherwise draw choice `value` inside `area`. Optional. */
    bool (*draw_choice)(const char *key, int value, lv_layer_t *layer, const lv_area_t *area);

    /* A sheet of the widget's own instead of the generated one (ui_sheet_* below). */
    void (*open)(void);

    uint8_t order;                  /* core pages only: place among them, low first */
} ui_settings_page_t;

/**
 * A Settings card that belongs to no widget: a core service's (Wi-Fi, time, location).
 * These come before the widgets' cards, sorted by page->order. `name` is what
 * ui_settings_page_open() takes.
 */
void ui_settings_page_add(const char *name, const ui_settings_page_t *page);
#define UI_SETTINGS_PAGE_REGISTER(name_, page_) \
    static void __attribute__((constructor)) ui_settings_page_register_##page_(void) \
    { ui_settings_page_add(name_, &(page_)); }

/* ----------------------------------------------------------------- Widget --- */

typedef struct ui_widget {
    const char *name;           /* id: the folder name, used in the ui.layout setting */
    const char *title;          /* shown in Settings > Dashboard */
    const char *description;    /* one line for the same list */
    uint8_t     order;          /* place in Settings and in the default layout, low first */
    uint8_t     weight;         /* share of the page width next to other cards */
    uint16_t    min_w;          /* narrowest width that still looks right, px; limits what shares a page */
    uint16_t    max_w;          /* widest it should get, px, 0 = no limit; a page with room to spare
                                 * gives it to the other cards, or centres them */
    bool        default_off;    /* not in the default layout: switched on in Settings > Dashboard */

    /* Build the card once (ui_card_create() is the usual start) and show its "no data yet" state. */
    lv_obj_t *(*create)(lv_obj_t *parent);
    /* New data on a topic. data may be NULL ("nothing yet"). Optional. */
    void (*update)(const char *topic, const void *data);
    /* Once a second, for clocks and progress bars. Optional. */
    void (*tick)(void);

    /* Start the widget's service (data fetching), also without a display. Optional. */
    esp_err_t (*start)(void);
    /* Register the widget's serial console commands (esp_console). Optional. */
    void (*console)(void);
    /* Card on the Settings screen. Optional. */
    const ui_settings_page_t *settings;
} ui_widget_t;

/** Add a widget. Safe in a constructor; UI_WIDGET_REGISTER does that. */
void ui_widget_register(const ui_widget_t *w);

#define UI_WIDGET_REGISTER(w_) \
    static void __attribute__((constructor)) ui_widget_register_##w_(void) { ui_widget_register(&(w_)); }

/** Registered widgets, sorted by order. */
int                ui_widget_n(void);
const ui_widget_t *ui_widget_at(int idx);
int                ui_widget_find(const char *name);    /* index, -1 if not built */

/** Start every widget's service. The core calls this once the network is up. */
void ui_widgets_start(void);
/** Register every widget's console commands. The core's console calls this. */
void ui_widgets_console(void);

/**
 * Now, as widgets should show it: the system time, or the fixed time of the "time"
 * topic while one is published (the simulator's screenshots). For clocks and dates.
 */
time_t ui_time(void);

/** Send data to every widget's update(). With the LVGL lock held. */
void ui_publish(const char *topic, const void *data);

/**
 * Take the LVGL lock from another task. false: no UI (headless) or timeout; then do
 * not touch LVGL and do not call ui_unlock().
 */
bool ui_lock(void);
void ui_unlock(void);

/*
 * Mock data for screenshots (the PC simulator's --shots mode). A widget's preview.c,
 * built only by the simulator, registers a function that is called with the LVGL lock
 * held, after ui_init():
 *   UI_PREVIEW_DATA   set mock settings and publish mock data
 *   UI_PREVIEW_SHEET  the widget's settings sheet was just opened; fill it in for the shot
 */
typedef enum { UI_PREVIEW_DATA, UI_PREVIEW_SHEET } ui_preview_step_t;
typedef void (*ui_preview_fn_t)(const char *widget, ui_preview_step_t step);
void ui_preview_register(const char *widget, ui_preview_fn_t fn);
void ui_previews_run(ui_preview_step_t step, const char *widget);  /* widget NULL = all */

#define UI_PREVIEW_REGISTER(widget_, fn_) \
    static void __attribute__((constructor)) ui_preview_register_##fn_(void) { ui_preview_register(widget_, fn_); }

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
    bool         rain;          /* falling code in front of it (ui_rain.c) */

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
    lv_style_t screen, sheet, card;     /* sheet: the screen's background without the falling code */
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

/* ---------------------------------------------------------------- Helpers --- */

lv_obj_t *ui_card_create(lv_obj_t *parent);     /* card: full height, column layout, card style */
lv_obj_t *ui_box(lv_obj_t *parent);             /* bare object: no style, not clickable or scrollable */
lv_obj_t *ui_row(lv_obj_t *parent);             /* transparent flex row, full width */
lv_obj_t *ui_col(lv_obj_t *parent);             /* transparent flex column, content size */
lv_obj_t *ui_divider(lv_obj_t *parent);         /* full-width line */
lv_obj_t *ui_label(lv_obj_t *parent, const lv_style_t *style, const char *text);
lv_obj_t *ui_label_line(lv_obj_t *parent, const lv_style_t *style, int32_t width);  /* one line, "..." */
lv_obj_t *ui_label_fill(lv_obj_t *parent, const lv_style_t *style, const char *text); /* one line, fills a row */
lv_obj_t *ui_icon(lv_obj_t *parent, const lv_style_t *style, bool weather, uint32_t codepoint);
void      ui_icon_set(lv_obj_t *icon, uint32_t codepoint);
void      ui_show(lv_obj_t *obj, bool on);
/* Heading row: icon, caption, trailing small label (returned). caption_out gets the caption label.
 * icon_cp: a Material icon (IC_*), a weather icon as WI_* | UI_ICON_WX, or 0 for none. */
#define UI_ICON_WX 0x80000000u
lv_obj_t *ui_card_header(lv_obj_t *card, uint32_t icon_cp, const char *caption, lv_obj_t **caption_out);

/* Buttons and text for settings sheets. */
lv_obj_t *ui_button(lv_obj_t *parent, int32_t w, int32_t h, const lv_style_t *style);  /* pressable, centred row */
lv_obj_t *ui_one_line(lv_obj_t *parent, const lv_style_t *style, const char *text);   /* full width, "..." */
lv_obj_t *ui_text_field(lv_obj_t *parent);      /* one-line text area in the shared look */
void      ui_keyboard_style(lv_obj_t *kb);      /* button matrix as an on-screen keyboard */

/* Full on-screen keyboard: digits, letters, capitals (ABC) and symbols (#+=), typing into
 * the text area set with ui_keyboard_set_target(). The last key is labelled `action`
 * ("Save", "Connect") and calls on_action(ctx). Position and size it like any object. */
lv_obj_t *ui_keyboard_create(lv_obj_t *parent, const char *action, void (*on_action)(void *ctx), void *ctx);
void      ui_keyboard_set_target(lv_obj_t *kb, lv_obj_t *ta);     /* a new target starts in lower case */

/* ----------------------------------------------------------------- Sheets --- */

/*
 * Full-screen sheets over the dashboard, for a widget's own settings page. A sheet has
 * a back button that returns to the Settings screen. Build the content with absolute
 * positions: the screen is 1920 x 480, keep UI_SHEET_MARGIN to the edges.
 */
#define UI_SHEET_MARGIN 24
lv_obj_t *ui_sheet_create(const char *title);   /* hidden; back button and heading at the top */
void      ui_sheet_open(lv_obj_t *sheet);       /* hides every other sheet and shows this one */
void      ui_settings_open(void);               /* back to the Settings screen */

void        ui_format_time(time_t t, char *out, size_t n);  /* "08:15" today, "Wed 08:15"/"Nov 24" otherwise */
const char *ui_weekday_short(int wday);                     /* 0 = "Sun" */

#ifdef __cplusplus
}
#endif
