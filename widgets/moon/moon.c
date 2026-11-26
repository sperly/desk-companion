/*
 * Moon widget: the moon drawn in its current phase, the phase name, how much of it is
 * lit and its age, and the dates of the next new and full moon. In the southern
 * hemisphere (from the location's latitude) the picture is mirrored, as seen there.
 *
 * The phase is the mean synodic month from a known new moon; it is within about half
 * a day of the true phase, plenty for a glance.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "location.h"
#include "settings.h"
#include "ui_widget.h"

#define SYNODIC_DAYS 29.530588853
#define NEW_MOON_REF 947182440.0    /* 2000-01-06 18:14 UTC, a new moon */

static lv_obj_t *s_disc, *s_phase, *s_lit, *s_age, *s_next1, *s_next2, *s_trail;
static double s_frac;               /* 0 = new, 0.5 = full */
static bool s_south;
static time_t s_shown_min = -1;
static bool s_dirty = true;

static double phase_at(time_t t)
{
    const double p = fmod(((double)t - NEW_MOON_REF) / 86400.0 / SYNODIC_DAYS, 1.0);
    return p < 0 ? p + 1.0 : p;
}

static const char *phase_name(double p)
{
    static const char *const names[] = { "New moon",  "Waxing crescent", "First quarter", "Waxing gibbous",
                                         "Full moon", "Waning gibbous",  "Last quarter",  "Waning crescent" };
    return names[(int)floor(p * 8.0 + 0.5) % 8];
}

/* The next time the phase is `target` (0 new, 0.5 full) after t. */
static time_t next_phase(time_t t, double target)
{
    double d = target - phase_at(t);
    if (d <= 0.0) {
        d += 1.0;
    }
    return t + (time_t)(d * SYNODIC_DAYS * 86400.0);
}

/* ============================================================== Drawing == */

static void hline(lv_layer_t *layer, int32_t x1, int32_t x2, int32_t y, lv_color_t c)
{
    if (x2 < x1) {
        return;
    }
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = c;
    r.radius = 0;
    const lv_area_t a = { x1, y, x2, y };
    lv_draw_rect(layer, &r, &a);
}

static void disc_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    const int32_t cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    const int32_t R = LV_MIN(lv_area_get_width(&a), lv_area_get_height(&a)) / 2 - 2;
    const ui_theme_t *t = ui_theme_current();
    const lv_color_t dark = lv_color_mix(lv_color_hex(0x2A2F3D), lv_color_hex(t->card), 200);
    const lv_color_t lit = lv_color_hex(t->dark ? 0xF2EEE3 : 0xE4DBC2);   /* a shade darker on light cards */

    /* The dark disc, then the lit part row by row: between the limb and the terminator,
     * an ellipse whose half-width is R*cos(2*pi*phase). */
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.radius = LV_RADIUS_CIRCLE;
    r.bg_color = dark;
    const lv_area_t full = { cx - R, cy - R, cx + R, cy + R };
    lv_draw_rect(layer, &r, &full);

    const double k = cos(2.0 * M_PI * s_frac);
    const bool waxing = s_frac < 0.5;
    for (int32_t y = -R; y <= R; y++) {
        const double w = sqrt((double)R * R - (double)y * y);
        double x1, x2;                  /* lit span, + = east (right in the north) */
        if (waxing) {
            x1 = w * k;
            x2 = w;
        } else {
            x1 = -w;
            x2 = -w * k;
        }
        if (s_south) {
            const double tmp = -x2;
            x2 = -x1;
            x1 = tmp;
        }
        hline(layer, cx + (int32_t)lround(x1), cx + (int32_t)lround(x2) - 1, cy + y, lit);
    }
    /* A rim smooths the stepped edge. */
    lv_draw_rect_dsc_init(&r);
    r.radius = LV_RADIUS_CIRCLE;
    r.bg_opa = LV_OPA_TRANSP;
    r.border_width = 3;
    r.border_color = lv_color_hex(t->dark ? t->divider : t->muted);
    r.border_opa = LV_OPA_COVER;
    const lv_area_t rim = { cx - R - 1, cy - R - 1, cx + R + 1, cy + R + 1 };
    lv_draw_rect(layer, &r, &rim);
}

/* ================================================================== Card == */

static void date_text(time_t t, char *out, size_t n)
{
    static const char *const mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct",
                                       "Nov", "Dec" };
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(out, n, "%s %d %s", ui_weekday_short(tm.tm_wday), tm.tm_mday, mon[tm.tm_mon]);
}

static void show(void)
{
    if (!s_disc) {
        return;
    }
    const time_t now = ui_time();
    location_t loc;
    s_south = location_get(&loc) && loc.lat < 0;
    lv_label_set_text(s_trail, loc.name);
    s_frac = phase_at(now);

    lv_label_set_text(s_phase, phase_name(s_frac));
    char text[48];
    const double illum = (1.0 - cos(2.0 * M_PI * s_frac)) / 2.0;
    snprintf(text, sizeof(text), "%d %% lit", (int)lround(illum * 100.0));
    lv_label_set_text(s_lit, text);
    snprintf(text, sizeof(text), "%.1f days old", s_frac * SYNODIC_DAYS);
    lv_label_set_text(s_age, text);

    const time_t nf = next_phase(now, 0.5), nn = next_phase(now, 0.0);
    char d[24];
    date_text(nf < nn ? nf : nn, d, sizeof(d));
    snprintf(text, sizeof(text), "%s  %s", nf < nn ? "Full" : "New", d);
    lv_label_set_text(s_next1, text);
    date_text(nf < nn ? nn : nf, d, sizeof(d));
    snprintf(text, sizeof(text), "%s  %s", nf < nn ? "New" : "Full", d);
    lv_label_set_text(s_next2, text);

    s_shown_min = now / 60;
    s_dirty = false;
    lv_obj_invalidate(s_disc);
}

static lv_obj_t *moon_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 8, 0);
    s_trail = ui_card_header(card, WI_NIGHT_CLEAR | UI_ICON_WX, "MOON", NULL);

    lv_obj_t *row = ui_row(card);
    lv_obj_set_flex_grow(row, 1);
    lv_obj_set_style_pad_gap(row, 28, 0);
    s_disc = ui_box(row);
    lv_obj_set_size(s_disc, 236, 236);
    lv_obj_add_event_cb(s_disc, disc_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    lv_obj_t *info = ui_col(row);
    lv_obj_set_flex_grow(info, 1);
    lv_obj_set_style_pad_gap(info, 6, 0);
    s_phase = ui_label(info, &g_st.text_strong, "");
    s_lit = ui_label(info, &g_st.accent_text, "");
    s_age = ui_label(info, &g_st.text_muted, "");
    lv_obj_t *gap = ui_box(info);
    lv_obj_set_size(gap, 1, 14);
    ui_label(info, &g_st.heading, "NEXT");
    s_next1 = ui_label(info, &g_st.text, "");
    s_next2 = ui_label(info, &g_st.text, "");
    show();
    return card;
}

static void moon_tick(void)
{
    if (s_dirty || ui_time() / 60 != s_shown_min) {
        show();
    }
}

static void moon_update(const char *topic, const void *data)
{
    if (strcmp(topic, "time") == 0 || strcmp(topic, "theme") == 0) {
        show();
    }
}

static void on_location(const char *key, void *ctx)
{
    s_dirty = true;
}

static esp_err_t moon_start(void)
{
    return settings_add_listener("location.", on_location, NULL);
}

static const ui_widget_t s_widget = {
    .name = "moon",
    .title = "Moon phase",
    .description = "Today's moon and the next full and new moon",
    .order = 95,
    .weight = 30,
    .min_w = 520,
    .default_off = true,
    .create = moon_create,
    .update = moon_update,
    .tick = moon_tick,
    .start = moon_start,
};
UI_WIDGET_REGISTER(s_widget)
