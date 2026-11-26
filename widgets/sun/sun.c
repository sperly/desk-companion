/*
 * Sun widget: sunrise, sunset and day length for the location (Settings > Location),
 * a band showing the light over the day with a marker for now, and optionally the
 * golden and blue hours (sun.golden, sun.blue).
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "location.h"
#include "settings.h"
#include "sun.h"
#include "ui_widget.h"

/* ================================================================ Settings == */

typedef struct {
    bool golden;
    bool blue;
} sun_cfg_t;

static sun_cfg_t s_cfg;

static const setting_def_t s_defs[] = {
    { .key = "sun.golden", .label = "Golden hour", .help = "Show the golden hours (sun from -4 to +6 degrees)",
      .type = SETTING_BOOL, .max = 1, .def_int = 1, .nvs_key = "sun_golden", SETTING_FIELD(sun_cfg_t, golden) },
    { .key = "sun.blue", .label = "Blue hour", .help = "Show the blue hours (sun from -6 to -4 degrees)",
      .type = SETTING_BOOL, .max = 1, .def_int = 1, .nvs_key = "sun_blue", SETTING_FIELD(sun_cfg_t, blue) },
};

static const settings_group_t s_group = SETTINGS_GROUP("sun", "Sun", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

static bool page_summary(char *value, size_t n)
{
    sun_cfg_t c;
    settings_read(&s_group, &c);
    snprintf(value, n, "%s", c.golden && c.blue ? "Golden and blue hours"
                             : c.golden         ? "Golden hours"
                             : c.blue           ? "Blue hours"
                                                : "Sunrise and sunset");
    return true;
}

static const ui_settings_page_t s_page = {
    .group = "sun",
    .title = "SUN",
    .help = "The place is set in Settings > Location.",
    .summary = page_summary,
};

/* ==================================================================== Band == */

typedef enum { LIGHT_NIGHT, LIGHT_TWILIGHT, LIGHT_BLUE, LIGHT_GOLDEN, LIGHT_DAY } light_t;

#define BAND_SAMPLES 288            /* every 5 minutes */
#define SEGS_MAX     24

static struct {
    light_t light;
    uint16_t from, to;              /* sample range */
} s_seg[SEGS_MAX];
static int s_seg_n;
static int32_t s_now_sample = -1;

static light_t light_at(double elev, const sun_cfg_t *c)
{
    if (elev >= SUN_GOLDEN_TOP) return LIGHT_DAY;
    if (elev >= SUN_RISE_SET) return c->golden ? LIGHT_GOLDEN : LIGHT_DAY;
    if (elev >= SUN_BLUE_TOP) return c->golden ? LIGHT_GOLDEN : LIGHT_TWILIGHT;
    if (elev >= SUN_BLUE_LOW) return c->blue ? LIGHT_BLUE : LIGHT_TWILIGHT;
    return LIGHT_NIGHT;
}

static lv_color_t light_color(light_t l)
{
    const ui_theme_t *t = ui_theme_current();
    switch (l) {
    case LIGHT_DAY:      return lv_color_hex(0x8CC4F2);
    case LIGHT_GOLDEN:   return lv_color_hex(0xF2A93B);
    case LIGHT_BLUE:     return lv_color_hex(0x2E59C9);
    case LIGHT_TWILIGHT: return lv_color_hex(0x55688F);
    case LIGHT_NIGHT:
    default:             return lv_color_mix(lv_color_hex(t->text), lv_color_hex(t->card), t->dark ? 22 : 40);
    }
}

static void band_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    const int32_t w = lv_area_get_width(&a);
    const ui_theme_t *t = ui_theme_current();
    const int32_t bar_y1 = a.y1, bar_y2 = a.y1 + 26;

    lv_draw_rect_dsc_t r;
    for (int i = 0; i < s_seg_n; i++) {
        lv_draw_rect_dsc_init(&r);
        r.bg_color = light_color(s_seg[i].light);
        r.radius = 0;
        lv_area_t s = { a.x1 + (int32_t)s_seg[i].from * w / BAND_SAMPLES, bar_y1,
                        a.x1 + (int32_t)s_seg[i].to * w / BAND_SAMPLES - 1, bar_y2 };
        lv_draw_rect(layer, &r, &s);
    }
    /* Hour ticks and labels every 6 hours. */
    lv_draw_label_dsc_t ld;
    for (int h = 0; h <= 24; h += 6) {
        const int32_t x = a.x1 + h * (w - 1) / 24;
        lv_draw_line_dsc_t l;
        lv_draw_line_dsc_init(&l);
        l.p1.x = x; l.p1.y = bar_y2 + 1;
        l.p2.x = x; l.p2.y = bar_y2 + 7;
        l.width = 2;
        l.color = lv_color_hex(t->muted);
        lv_draw_line(layer, &l);
        if (h > 0 && h < 24) {
            lv_draw_label_dsc_init(&ld);
            char txt[4];
            snprintf(txt, sizeof(txt), "%02d", h);
            ld.text = txt;
            ld.text_local = 1;
            ld.font = lv_obj_get_style_text_font(obj, 0);
            ld.color = lv_color_hex(t->muted);
            ld.align = LV_TEXT_ALIGN_CENTER;
            const lv_area_t la = { x - 30, bar_y2 + 8, x + 30, a.y2 };
            lv_draw_label(layer, &ld, &la);
        }
    }
    /* Now: a marker across the band. */
    if (s_now_sample >= 0) {
        const int32_t x = a.x1 + s_now_sample * w / (BAND_SAMPLES * 5);
        lv_draw_rect_dsc_init(&r);
        r.bg_color = lv_color_hex(t->text);
        r.radius = 2;
        r.border_width = 2;
        r.border_color = lv_color_hex(t->card);
        r.border_opa = LV_OPA_COVER;
        const lv_area_t m = { x - 3, bar_y1 - 6, x + 3, bar_y2 + 6 };
        lv_draw_rect(layer, &r, &m);
    }
}

/* ==================================================================== Card == */

static lv_obj_t *s_trail, *s_body, *s_msg, *s_rise, *s_set, *s_len, *s_len_diff, *s_band;
static lv_obj_t *s_golden_row, *s_golden, *s_blue_row, *s_blue;
static lv_obj_t *s_golden_dot, *s_blue_dot;
static lv_style_t s_big;
static bool s_big_init, s_dirty = true;
static time_t s_shown_min = -1;

static void style_update(void)
{
    const ui_theme_t *t = ui_theme_current();
    if (!s_big_init) {
        lv_style_init(&s_big);
        s_big_init = true;
    }
    lv_style_set_text_font(&s_big, ui_font(t->family, t->family == UI_SANS ? UI_LIGHT : UI_REGULAR, 60));
    lv_style_set_text_color(&s_big, lv_color_hex(t->text));
    lv_obj_report_style_change(&s_big);
}

static void hhmm(time_t t, char *out, size_t n)
{
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(out, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

/* "07:20-07:41   15:18-15:39": the morning and evening spans with the sun between two
 * elevations. Near the poles one span, all day, or none. */
static void spans(const struct tm *d, const location_t *loc, double low, double high, char *out, size_t n)
{
    const sun_cross_t lo = sun_crossing(d->tm_year + 1900, d->tm_mon + 1, d->tm_mday, loc->lat, loc->lon, low);
    const sun_cross_t hi = sun_crossing(d->tm_year + 1900, d->tm_mon + 1, d->tm_mday, loc->lat, loc->lon, high);
    char a[8], b[8], c[8], e[8];
    if (lo.down_all_day || hi.up_all_day) {
        snprintf(out, n, "None today");             /* never that high, or always above it */
    } else if (lo.up_all_day && hi.down_all_day) {
        snprintf(out, n, "All day");
    } else if (lo.up_all_day) {
        hhmm(hi.rise, a, sizeof(a));
        hhmm(hi.set, b, sizeof(b));
        snprintf(out, n, "Until %s, from %s", a, b);
    } else if (hi.down_all_day) {
        hhmm(lo.rise, a, sizeof(a));
        hhmm(lo.set, b, sizeof(b));
        snprintf(out, n, "%s-%s", a, b);
    } else {
        hhmm(lo.rise, a, sizeof(a));
        hhmm(hi.rise, b, sizeof(b));
        hhmm(hi.set, c, sizeof(c));
        hhmm(lo.set, e, sizeof(e));
        snprintf(out, n, "%s-%s   %s-%s", a, b, c, e);
    }
}

static int32_t day_length_min(const struct tm *d, const location_t *loc, bool *up, bool *down)
{
    const sun_cross_t s =
        sun_crossing(d->tm_year + 1900, d->tm_mon + 1, d->tm_mday, loc->lat, loc->lon, SUN_RISE_SET);
    *up = s.up_all_day;
    *down = s.down_all_day;
    return s.up_all_day ? 1440 : s.down_all_day ? 0 : (int32_t)((s.set - s.rise) / 60);
}

static void show(void)
{
    if (!s_body) {
        return;
    }
    const time_t now = ui_time();
    location_t loc;
    const bool have = location_get(&loc);
    lv_label_set_text(s_trail, loc.name);
    ui_show(s_body, have);
    ui_show(s_msg, !have);
    s_shown_min = now / 60;
    s_dirty = false;
    if (!have) {
        lv_label_set_text(s_msg, loc.name[0] ? "Looking up the location..."
                                             : "Set the location in Settings > Location.");
        return;
    }
    sun_cfg_t cfg;
    settings_read(&s_group, &cfg);

    struct tm today;
    localtime_r(&now, &today);
    /* Rise and set of the local date: the UTC day is right for longitudes near ours. */
    const sun_cross_t rs = sun_crossing(today.tm_year + 1900, today.tm_mon + 1, today.tm_mday, loc.lat, loc.lon,
                                        SUN_RISE_SET);
    char a[24];
    if (rs.up_all_day || rs.down_all_day) {
        lv_label_set_text(s_rise, "--:--");
        lv_label_set_text(s_set, "--:--");
    } else {
        hhmm(rs.rise, a, sizeof(a));
        lv_label_set_text(s_rise, a);
        hhmm(rs.set, a, sizeof(a));
        lv_label_set_text(s_set, a);
    }

    bool up, down;
    const int32_t len = day_length_min(&today, &loc, &up, &down);
    char text[64];
    if (up) {
        snprintf(text, sizeof(text), "Sun up all day");
    } else if (down) {
        snprintf(text, sizeof(text), "Sun below the horizon all day");
    } else {
        snprintf(text, sizeof(text), "Day %d h %02d min", (int)(len / 60), (int)(len % 60));
    }
    lv_label_set_text(s_len, text);
    struct tm yday = today;
    yday.tm_mday--;
    yday.tm_isdst = -1;
    mktime(&yday);
    bool yu, yd;
    const int32_t diff = len - day_length_min(&yday, &loc, &yu, &yd);
    if (!up && !down && !yu && !yd) {
        snprintf(text, sizeof(text), "%s%d min since yesterday", diff >= 0 ? "+" : "-",
                 (int)(diff < 0 ? -diff : diff));
    } else {
        text[0] = '\0';
    }
    lv_label_set_text(s_len_diff, text);

    ui_show(s_golden_row, cfg.golden);
    ui_show(s_blue_row, cfg.blue);
    if (cfg.golden) {
        spans(&today, &loc, SUN_BLUE_TOP, SUN_GOLDEN_TOP, text, sizeof(text));
        lv_label_set_text(s_golden, text);
    }
    if (cfg.blue) {
        spans(&today, &loc, SUN_BLUE_LOW, SUN_BLUE_TOP, text, sizeof(text));
        lv_label_set_text(s_blue, text);
    }
    lv_obj_set_style_bg_color(s_golden_dot, light_color(LIGHT_GOLDEN), 0);
    lv_obj_set_style_bg_color(s_blue_dot, light_color(LIGHT_BLUE), 0);

    /* The band: light every 5 minutes over the local day. */
    struct tm mid = today;
    mid.tm_hour = mid.tm_min = mid.tm_sec = 0;
    mid.tm_isdst = -1;
    const time_t t0 = mktime(&mid);
    s_seg_n = 0;
    for (int i = 0; i < BAND_SAMPLES; i++) {
        const light_t l = light_at(sun_elevation(t0 + i * 300 + 150, loc.lat, loc.lon), &cfg);
        if (s_seg_n > 0 && s_seg[s_seg_n - 1].light == l) {
            s_seg[s_seg_n - 1].to = (uint16_t)(i + 1);
        } else if (s_seg_n < SEGS_MAX) {
            s_seg[s_seg_n].light = l;
            s_seg[s_seg_n].from = (uint16_t)i;
            s_seg[s_seg_n++].to = (uint16_t)(i + 1);
        }
    }
    s_now_sample = (int32_t)((now - t0) / 60);      /* minutes into the day */
    lv_obj_invalidate(s_band);
}

static lv_obj_t *legend(lv_obj_t *parent, const char *name, lv_obj_t **dot, lv_obj_t **value)
{
    lv_obj_t *r = ui_row(parent);
    lv_obj_set_style_pad_gap(r, 12, 0);
    *dot = ui_box(r);
    lv_obj_set_size(*dot, 16, 16);
    lv_obj_set_style_radius(*dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(*dot, LV_OPA_COVER, 0);
    lv_obj_t *n = ui_label(r, &g_st.text_muted, name);
    lv_obj_set_width(n, 150);
    *value = ui_label(r, &g_st.text, "");
    return r;
}

static lv_obj_t *big_time(lv_obj_t *parent, const char *caption, lv_obj_t **value)
{
    lv_obj_t *c = ui_col(parent);
    lv_obj_set_style_pad_gap(c, 0, 0);
    ui_label(c, &g_st.text_muted, caption);
    *value = ui_label(c, &s_big, "--:--");
    return c;
}

static lv_obj_t *sun_create(lv_obj_t *parent)
{
    style_update();
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 8, 0);
    s_trail = ui_card_header(card, WI_DAY_SUNNY | UI_ICON_WX, "SUN", NULL);

    s_msg = ui_label(card, &g_st.text_muted, "");
    s_body = ui_col(card);
    lv_obj_set_width(s_body, lv_pct(100));
    lv_obj_set_flex_grow(s_body, 1);
    lv_obj_set_style_pad_gap(s_body, 8, 0);

    lv_obj_t *top = ui_row(s_body);
    lv_obj_set_style_pad_gap(top, 36, 0);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    big_time(top, "Sunrise", &s_rise);
    big_time(top, "Sunset", &s_set);
    lv_obj_t *len = ui_col(top);
    lv_obj_set_style_pad_bottom(len, 10, 0);
    s_len = ui_label(len, &g_st.text_strong, "");
    s_len_diff = ui_label(len, &g_st.small_muted, "");

    s_band = ui_box(s_body);
    lv_obj_set_size(s_band, lv_pct(100), 58);
    lv_obj_set_style_pad_top(s_band, 8, 0);
    lv_obj_add_style(s_band, &g_st.small_muted, 0);
    lv_obj_add_event_cb(s_band, band_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    s_golden_row = legend(s_body, "Golden hour", &s_golden_dot, &s_golden);
    s_blue_row = legend(s_body, "Blue hour", &s_blue_dot, &s_blue);
    show();
    return card;
}

static void sun_tick(void)
{
    if (s_dirty || ui_time() / 60 != s_shown_min) {
        show();
    }
}

static void sun_update(const char *topic, const void *data)
{
    if (strcmp(topic, "theme") == 0) {
        style_update();
        show();                         /* the legend dots and band colours follow the theme */
    } else if (strcmp(topic, "time") == 0) {
        show();
    }
}

static void on_setting(const char *key, void *ctx)
{
    s_dirty = true;                     /* shown on the next tick, in the LVGL task */
}

static esp_err_t sun_start(void)
{
    settings_add_listener("sun.", on_setting, NULL);
    return settings_add_listener("location.", on_setting, NULL);
}

static const ui_widget_t s_widget = {
    .name = "sun",
    .title = "Sunrise and sunset",
    .description = "Sun times, day length and golden hours",
    .order = 90,
    .weight = 36,
    .min_w = 600,
    .default_off = true,
    .create = sun_create,
    .update = sun_update,
    .tick = sun_tick,
    .start = sun_start,
    .settings = &s_page,
};
UI_WIDGET_REGISTER(s_widget)
