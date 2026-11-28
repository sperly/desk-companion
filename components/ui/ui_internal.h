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

/* Dashboard layout (ui.c). Changes are applied at once and saved to ui.layout. */
bool ui_layout_enabled(int widget);
int  ui_layout_enabled_count(void);
bool ui_layout_set_enabled(int widget, bool on);  /* false: refused (the last widget stays) */
void ui_layout_reset(void);                       /* default layout, ui.layout cleared */
