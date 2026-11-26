/*
 * Weather widget card: current conditions and a three-day forecast for the chosen place.
 *
 * Topic "weather": const weather_data_t *, NULL = no data yet. Published by the
 * service (weather_card_push) and by the preview.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ui_widget.h"
#include "weather.h"

/* "-3" with a real minus sign, rounded; avoids "-0". */
static void fmt_temp(char *out, size_t n, float v)
{
    const int t = (int)lroundf(v);
    if (t < 0) {
        snprintf(out, n, "\xE2\x88\x92%d", -t);
    } else {
        snprintf(out, n, "%d", t);
    }
}

static lv_obj_t *s_wx_place, *s_wx_updated, *s_wx_icon, *s_wx_temp, *s_wx_unit, *s_wx_cond, *s_wx_feels, *s_wx_wind;
static lv_obj_t *s_wx_msg;
static lv_obj_t *s_wx_body;
static struct {
    lv_obj_t *day, *icon, *range, *rain;
} s_fc[3];

static uint32_t wx_icon(int code, bool day)
{
    switch (code) {
    case 0:  return day ? WI_DAY_SUNNY : WI_NIGHT_CLEAR;
    case 1: case 2: return day ? WI_DAY_CLOUDY : WI_NIGHT_CLOUDY;
    case 3:  return WI_CLOUDY;
    case 45: case 48: return WI_FOG;
    case 51: case 53: case 55: case 56: case 57: return WI_SPRINKLE;
    case 61: case 63: case 65: return WI_RAIN;
    case 80: case 81: case 82: return WI_SHOWERS;
    case 66: case 67: return WI_SLEET;
    case 71: case 73: case 75: case 77: case 85: case 86: return WI_SNOW;
    case 95: case 96: case 99: return WI_THUNDER;
    default: return WI_CLOUDY;
    }
}

static void weather_show(const weather_data_t *w);

static lv_obj_t *weather_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 10, 0);

    s_wx_updated = ui_card_header(card, IC_PLACE, "WEATHER", &s_wx_place);

    s_wx_msg = ui_label(card, &g_st.text_muted, "Waiting for weather data...");
    ui_show(s_wx_msg, false);

    s_wx_body = ui_box(card);
    lv_obj_set_size(s_wx_body, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_wx_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_wx_body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_gap(s_wx_body, 8, 0);

    /* Current conditions */
    lv_obj_t *cur = ui_row(s_wx_body);
    lv_obj_set_style_pad_gap(cur, 14, 0);
    lv_obj_set_flex_align(cur, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_wx_icon = ui_icon(cur, &g_st.icon_wx_xl, true, WI_DAY_SUNNY);
    lv_obj_set_width(s_wx_icon, 118);
    lv_obj_set_style_text_align(s_wx_icon, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *temp = ui_row(cur);
    lv_obj_set_size(temp, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(temp, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    s_wx_temp = ui_label(temp, &g_st.big_temp, "--");
    s_wx_unit = ui_label(temp, &g_st.temp_unit, "\xC2\xB0");

    lv_obj_t *info = ui_col(cur);
    lv_obj_set_style_pad_gap(info, 4, 0);
    lv_obj_set_flex_grow(info, 1);
    s_wx_cond = ui_label_line(info, &g_st.text_strong, lv_pct(100));
    s_wx_feels = ui_label_line(info, &g_st.text_muted, lv_pct(100));
    s_wx_wind = ui_label_line(info, &g_st.text_muted, lv_pct(100));
    lv_obj_set_width(info, 0);

    ui_divider(s_wx_body);

    /* Three-day forecast */
    lv_obj_t *fc = ui_row(s_wx_body);
    lv_obj_set_flex_align(fc, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *c = ui_col(fc);
        lv_obj_set_flex_grow(c, 1);
        lv_obj_set_width(c, 0);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_gap(c, 2, 0);
        s_fc[i].day = ui_label(c, &g_st.small_strong, "");
        s_fc[i].icon = ui_icon(c, &g_st.icon_wx_m, true, WI_CLOUDY);
        s_fc[i].range = ui_label(c, &g_st.temp_small, "");
        s_fc[i].rain = ui_label(c, &g_st.small_muted, "");
    }
    /* The service may have fetched before the UI existed. */
    weather_data_t w;
    weather_show(weather_get(&w) ? &w : NULL);
    return card;
}

static int weekday_of(const char *ymd)        /* "2026-11-26" -> 0=Sunday */
{
    int y, m, d;
    if (sscanf(ymd, "%d-%d-%d", &y, &m, &d) != 3) {
        return 0;
    }
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) {
        y--;
    }
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static void weather_show(const weather_data_t *w)
{
    if (!s_wx_place) {
        return;
    }
    ui_show(s_wx_msg, !w);
    ui_show(s_wx_body, w != NULL);
    if (!w) {
        lv_label_set_text(s_wx_place, "WEATHER");
        lv_label_set_text(s_wx_updated, "");
        return;
    }
    char b[96], a[16], c[16];
    lv_label_set_text(s_wx_place, w->place);
    ui_format_time(w->updated, b, sizeof(b));
    lv_label_set_text(s_wx_updated, b);

    ui_icon_set(s_wx_icon, wx_icon(w->code, w->is_day));
    fmt_temp(b, sizeof(b), w->temp);
    lv_label_set_text(s_wx_temp, b);
    snprintf(b, sizeof(b), "\xC2\xB0%s", w->imperial ? "F" : "C");
    lv_label_set_text(s_wx_unit, b);
    lv_label_set_text(s_wx_cond, weather_code_text(w->code));
    fmt_temp(a, sizeof(a), w->feels_like);
    snprintf(b, sizeof(b), "Feels like %s\xC2\xB0", a);
    lv_label_set_text(s_wx_feels, b);
    snprintf(b, sizeof(b), "Wind %.0f %s", w->wind, w->imperial ? "mph" : "m/s");
    lv_label_set_text(s_wx_wind, b);

    for (int i = 0; i < 3; i++) {
        const weather_day_t *d = &w->day[i + 1];
        lv_label_set_text(s_fc[i].day, ui_weekday_short(weekday_of(d->date)));
        ui_icon_set(s_fc[i].icon, wx_icon(d->code, true));
        fmt_temp(a, sizeof(a), d->tmax);
        fmt_temp(c, sizeof(c), d->tmin);
        snprintf(b, sizeof(b), "%s\xC2\xB0 / %s\xC2\xB0", a, c);
        lv_label_set_text(s_fc[i].range, b);
        if (d->precip_pct >= 0) {
            snprintf(b, sizeof(b), "Rain %d%%", d->precip_pct);
        } else {
            b[0] = '\0';
        }
        lv_label_set_text(s_fc[i].rain, b);
    }
}

/* Topic "weather": const weather_data_t *, NULL = no data yet. */
static void weather_update(const char *topic, const void *data)
{
    if (strcmp(topic, "weather") == 0) {
        weather_show(data);
    }
}

void weather_card_push(void)
{
    weather_data_t w;
    const bool have = weather_get(&w);
    if (ui_lock()) {
        ui_publish("weather", have ? &w : NULL);
        ui_unlock();
    }
}

static const ui_widget_t s_widget = {
    .name = "weather",
    .title = "Weather",
    .description = "Now and the next days for your place",
    .order = 20,
    .weight = 31,
    .min_w = 520,
    .create = weather_create,
    .update = weather_update,
    .start = weather_start,
    .console = weather_console,
    .settings = &weather_settings_page,
};
UI_WIDGET_REGISTER(s_widget)
