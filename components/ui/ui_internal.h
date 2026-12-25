#pragma once

/* Private to the ui component. Widgets use ui_widget.h only. */

#include "lvgl.h"
#include "settings.h"
#include "ui.h"
#include "ui_widget.h"

void ui_theme_init(int idx);
void ui_theme_apply(int idx);

/* Background images (ui_theme.c): the file chosen for a theme ("" for none), choosing one
 * (saved to ui.backgrounds; false if the setting is full), and why the last load failed. */
void        ui_background_get(int theme, char *out, size_t out_size);
bool        ui_background_set(int theme, const char *file);
const char *ui_background_error(void);
bool        ui_background_moves(void);          /* the current background changes from left to right */
uint32_t    ui_background_gen(void);            /* changes whenever the screen's background is restyled */

/* Aurora's own colours and glass (ui_theme.c), settings ui.aurora.*: see aurora_custom(). */
enum { UI_AURORA_BG, UI_AURORA_BG2, UI_AURORA_CARD, UI_AURORA_TEXT, UI_AURORA_ACCENT, UI_AURORA_ACCENT2, UI_AURORA_COLORS };
#define UI_AURORA_GLASS_DEFAULT 80
int         ui_aurora_theme(void);              /* its index, -1 if there is none */
const char *ui_aurora_key(int which);           /* the setting of colour `which` */
const char *ui_aurora_label(int which);         /* "Background left" */
uint32_t    ui_aurora_color(int which);         /* as shown now, 0xRRGGBB */
uint32_t    ui_aurora_default(int which);       /* as designed */
int         ui_aurora_glass(void);              /* 0-100 % see-through */
void        ui_aurora_hold(bool hold);          /* while held, ui_aurora_reload() waits for the release */

/* Colours as 0xRRGGBB: parsing "#RRGGBB", and to and from hue (degrees), saturation, value (0-1). */
bool     ui_color_parse(const char *s, uint32_t *out);
uint32_t ui_color_hsv(float h, float s, float v);
void     ui_color_to_hsv(uint32_t c, float *h, float *s, float *v);

/* Falling code as the screen background (ui_rain.c). For a theme with `rain`, an image of the
 * code falling over `base` (w x h RGB565 pixels, or NULL for the theme's colour); the rain
 * runs while it is shown. NULL for other themes or when out of memory, and the rain stops.
 * ui_rain_init() gives it the screen, to find what shows and to redraw it. */
const lv_image_dsc_t *ui_rain_background(const ui_theme_t *t, const uint16_t *base, int32_t w, int32_t h);
void ui_rain_init(lv_obj_t *screen);

/* Widgets (ui_widget.c) */
void ui_widgets_tick(void);
int ui_core_page_n(void);
const ui_settings_page_t *ui_core_page_at(int idx, const char **name);

/* State (ui.c, ui_settings.c) */
bool             ui_ready(void);                        /* ui_init() done */
const ui_host_t *ui_host(void);                         /* never NULL */

/* Settings sheets (ui_settings.c) */
lv_obj_t *ui_settings_button_create(lv_obj_t *parent);  /* gear button for the status strip */
void      ui_settings_init(lv_obj_t *screen);           /* builds the hidden sheets */
void      ui_settings_refresh(void);                    /* re-reads every card */
void      ui_backgrounds_open_from(lv_obj_t *back_to);  /* the background sheet; back returns to back_to */
void      ui_aurora_refresh(void);                      /* re-reads it, if it is built */
lv_obj_t *ui_sheet_create_back(const char *title, lv_event_cb_t back, void *user_data);

/* Dashboard layout (ui.c). Changes are applied at once and saved to ui.layout. */
bool ui_layout_enabled(int widget);
int  ui_layout_enabled_count(void);
bool ui_layout_set_enabled(int widget, bool on);  /* false: refused (the last widget stays) */
void ui_layout_reset(void);                       /* default layout, ui.layout cleared */
