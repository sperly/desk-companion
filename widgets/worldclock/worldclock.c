/*
 * World clock widget: the time in three cities, with day or night, the day relative to
 * here ("Tomorrow") and the difference to local time.
 */

#include <stdio.h>
#include <string.h>

#include "settings.h"
#include "ui_widget.h"
#include "worldclock.h"

typedef struct {
    lv_obj_t *city, *time, *icon, *day, *diff;
} column_t;

static column_t s_col[WORLDCLOCK_SLOTS];
static lv_style_t s_time_style;
static bool s_style_init, s_dirty = true;
static int s_shown_min = -1;

static void style_update(void)
{
    const ui_theme_t *t = ui_theme_current();
    if (!s_style_init) {
        lv_style_init(&s_time_style);
        s_style_init = true;
    }
    lv_style_set_text_font(&s_time_style, ui_font(t->family, t->family == UI_SANS ? UI_LIGHT : UI_REGULAR, 62));
    lv_style_set_text_color(&s_time_style, lv_color_hex(t->text));
    lv_obj_report_style_change(&s_time_style);
}

/* Local time minus UTC, in seconds, here. */
static int32_t here_offset(time_t t, struct tm *here)
{
    localtime_r(&t, here);
    const int64_t as_utc = worldclock_days(here->tm_year + 1900, here->tm_mon + 1, here->tm_mday) * 86400 +
                           here->tm_hour * 3600 + here->tm_min * 60 + here->tm_sec;
    return (int32_t)(as_utc - (int64_t)t);
}

static void show(void)
{
    if (!s_col[0].time) {
        return;
    }
    worldclock_cfg_t cfg;
    worldclock_settings(&cfg);
    const time_t now = ui_time();
    struct tm here;
    const int32_t here_off = here_offset(now, &here);
    const int64_t here_day = worldclock_days(here.tm_year + 1900, here.tm_mon + 1, here.tm_mday);

    for (int i = 0; i < WORLDCLOCK_SLOTS; i++) {
        const int c = cfg.city[i] < worldclock_city_count ? cfg.city[i] : 0;
        const worldclock_city_t *city = &worldclock_cities[c];
        int32_t off = 0;
        bool dst = false;
        worldclock_tz_offset(city->tz, now, &off, &dst);
        const time_t shifted = now + off;
        struct tm tm;
        gmtime_r(&shifted, &tm);

        lv_label_set_text(s_col[i].city, city->name);
        char text[48];
        snprintf(text, sizeof(text), "%02d:%02d", tm.tm_hour, tm.tm_min);
        lv_label_set_text(s_col[i].time, text);

        const bool day = tm.tm_hour >= 6 && tm.tm_hour < 18;
        ui_icon_set(s_col[i].icon, day ? WI_DAY_SUNNY : WI_NIGHT_CLEAR);
        const int64_t d = worldclock_days(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday) - here_day;
        snprintf(text, sizeof(text), "%s", d > 0 ? "Tomorrow" : d < 0 ? "Yesterday" : "Today");
        lv_label_set_text(s_col[i].day, text);

        const int32_t diff = off - here_off;
        const int32_t a = diff < 0 ? -diff : diff;
        if (diff == 0) {
            snprintf(text, sizeof(text), "Same as here");
        } else if (a % 3600) {
            snprintf(text, sizeof(text), "%c%d:%02d h", diff < 0 ? '-' : '+', (int)(a / 3600),
                     (int)(a % 3600 / 60));
        } else {
            snprintf(text, sizeof(text), "%c%d h", diff < 0 ? '-' : '+', (int)(a / 3600));
        }
        lv_label_set_text(s_col[i].diff, text);
    }
    s_shown_min = (int)(now / 60);
    s_dirty = false;
}

static lv_obj_t *worldclock_create(lv_obj_t *parent)
{
    style_update();
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 8, 0);
    ui_card_header(card, IC_SCHEDULE, "WORLD CLOCK", NULL);

    lv_obj_t *row = ui_row(card);
    lv_obj_set_flex_grow(row, 1);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < WORLDCLOCK_SLOTS; i++) {
        if (i) {
            lv_obj_t *sep = ui_box(row);
            lv_obj_add_style(sep, &g_st.divider, 0);
            lv_obj_set_size(sep, 2, lv_pct(70));
        }
        lv_obj_t *col = ui_col(row);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 0);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_gap(col, 4, 0);

        s_col[i].city = ui_label(col, &g_st.text_strong, "");
        lv_label_set_long_mode(s_col[i].city, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_max_width(s_col[i].city, lv_pct(100), 0);
        s_col[i].time = ui_label(col, &s_time_style, "--:--");

        lv_obj_t *dl = ui_row(col);
        lv_obj_set_width(dl, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_gap(dl, 8, 0);
        s_col[i].icon = ui_icon(dl, &g_st.icon_wx_s, true, WI_DAY_SUNNY);
        s_col[i].day = ui_label(dl, &g_st.text, "");
        s_col[i].diff = ui_label(col, &g_st.text_muted, "");
    }
    s_dirty = true;
    show();
    return card;
}

static void worldclock_update(const char *topic, const void *data)
{
    if (strcmp(topic, "theme") == 0) {
        style_update();
    } else if (strcmp(topic, "time") == 0) {
        show();
    }
}

static void worldclock_tick(void)
{
    if (s_dirty || ui_time() / 60 != s_shown_min) {
        show();
    }
}

static void on_setting(const char *key, void *ctx)
{
    s_dirty = true;                     /* shown on the next tick, in the LVGL task */
}

static esp_err_t worldclock_start(void)
{
    return settings_add_listener("worldclock.", on_setting, NULL);
}

static const ui_widget_t s_widget = {
    .name = "worldclock",
    .title = "World clock",
    .description = "The time in three cities of your choice",
    .order = 60,
    .weight = 40,
    .min_w = 640,
    .default_off = true,
    .create = worldclock_create,
    .update = worldclock_update,
    .tick = worldclock_tick,
    .start = worldclock_start,
    .settings = &worldclock_settings_page,
};
UI_WIDGET_REGISTER(s_widget)
