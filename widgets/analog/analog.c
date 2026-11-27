/*
 * Analogue clock widget: a dial drawn with LVGL's draw primitives, in one of several
 * styles (analog.style), with an optional second hand and date window. The colours come
 * from the current theme, so the dial follows a theme switch.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "settings.h"
#include "ui_widget.h"

typedef enum {
    STYLE_CLASSIC,              /* Arabic numerals, minute track */
    STYLE_ROMAN,                /* Roman numerals in serif, double ring */
    STYLE_STATION,              /* railway clock: bars, flat black hands, red second hand with a disc */
    STYLE_MINIMAL,              /* twelve short ticks, slim hands */
    STYLE_DOTS,                 /* twelve dots, rounded hands */
    STYLE_COUNT,
} dial_style_t;

/* ================================================================ Settings == */

typedef struct {
    uint8_t style;
    bool    seconds;
    bool    date;
} analog_cfg_t;

static analog_cfg_t s_cfg;
static const char *const s_style_names[] = { "classic", "roman", "station", "minimal", "dots", NULL };

static const setting_def_t s_defs[] = {
    { .key = "analog.style", .label = "Style", .help = "Look of the dial", .type = SETTING_ENUM,
      .max = STYLE_COUNT - 1, .enum_names = s_style_names, .def_int = STYLE_CLASSIC, .nvs_key = "an_style",
      SETTING_FIELD(analog_cfg_t, style) },
    { .key = "analog.seconds", .label = "Second hand", .help = "Show the second hand", .type = SETTING_BOOL,
      .max = 1, .def_int = 1, .nvs_key = "an_sec", SETTING_FIELD(analog_cfg_t, seconds) },
    { .key = "analog.date", .label = "Date", .help = "Show the day of the month on the dial", .type = SETTING_BOOL,
      .max = 1, .def_int = 1, .nvs_key = "an_date", SETTING_FIELD(analog_cfg_t, date) },
};

static const settings_group_t s_group = SETTINGS_GROUP("analog", "Analogue clock", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

static bool page_summary(char *value, size_t n)
{
    analog_cfg_t c;
    settings_read(&s_group, &c);
    const char *name = c.style < STYLE_COUNT ? s_style_names[c.style] : "?";
    snprintf(value, n, "%c%s%s", name[0] - 'a' + 'A', name + 1, c.seconds ? ", second hand" : "");
    return true;
}

static bool draw_choice(const char *key, int value, lv_layer_t *layer, const lv_area_t *a);

static const ui_settings_page_t s_page = {
    .group = "analog",
    .title = "ANALOGUE CLOCK",
    .summary = page_summary,
    .draw_choice = draw_choice,
};

/* ==================================================================== Dial == */

static lv_obj_t *s_dial;
static analog_cfg_t s_shown;
static time_t s_shown_t;

static lv_color_t col(uint32_t hex)
{
    return lv_color_hex(hex);
}

static void line(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t w, lv_color_t c,
                 bool round)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = x1; d.p1.y = y1;
    d.p2.x = x2; d.p2.y = y2;
    d.width = w;
    d.color = c;
    d.round_start = round;
    d.round_end = round;
    lv_draw_line(layer, &d);
}

static void disc(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, lv_color_t fill, int32_t border,
                 lv_color_t border_c, lv_opa_t fill_opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = fill;
    d.bg_opa = fill_opa;
    d.border_width = border;
    d.border_color = border_c;
    d.border_opa = border ? LV_OPA_COVER : LV_OPA_TRANSP;
    const lv_area_t a = { cx - r, cy - r, cx + r, cy + r };
    lv_draw_rect(layer, &d, &a);
}

static void text(lv_layer_t *layer, int32_t cx, int32_t cy, const char *s, const lv_font_t *f, lv_color_t c)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = s;
    d.text_local = 1;
    d.font = f;
    d.color = c;
    d.align = LV_TEXT_ALIGN_CENTER;
    const int32_t h = lv_font_get_line_height(f);
    const lv_area_t a = { cx - 60, cy - h / 2, cx + 60, cy + h / 2 };
    lv_draw_label(layer, &d, &a);
}

/* Point at `frac` of a turn (0 = 12 o'clock) and distance r from the centre. */
static void polar(int32_t cx, int32_t cy, float frac, float r, int32_t *x, int32_t *y)
{
    const float a = frac * 2.0f * (float)M_PI;
    *x = cx + (int32_t)lroundf(sinf(a) * r);
    *y = cy - (int32_t)lroundf(cosf(a) * r);
}

/* A hand from a little behind the centre to `len`. */
static void hand(lv_layer_t *layer, int32_t cx, int32_t cy, float frac, float len, float tail, int32_t w,
                 lv_color_t c, bool round)
{
    int32_t x1, y1, x2, y2;
    polar(cx, cy, frac + 0.5f, tail, &x1, &y1);
    polar(cx, cy, frac, len, &x2, &y2);
    line(layer, x1, y1, x2, y2, w, c, round);
}

/* The dial as `c` sets it, at the time in `tm`, centred in `a`. */
static void draw_dial(lv_layer_t *layer, const lv_area_t *a, const analog_cfg_t *c, const struct tm *tm_in)
{
    const int32_t size = LV_MIN(lv_area_get_width(a), lv_area_get_height(a));
    const int32_t cx = (a->x1 + a->x2) / 2, cy = (a->y1 + a->y2) / 2;
    const float R = (float)size / 2.0f - 4.0f;

    const ui_theme_t *t = ui_theme_current();
    const lv_color_t ink = col(t->text), muted = col(t->muted), accent = col(t->accent);
    const lv_color_t face = lv_color_mix(col(t->text), col(t->card), t->dark ? 18 : 12);
    const dial_style_t style = c->style < STYLE_COUNT ? (dial_style_t)c->style : STYLE_CLASSIC;
    const struct tm tm = *tm_in;
    const float sec = (float)tm.tm_sec;
    const float min = (float)tm.tm_min + sec / 60.0f;
    const float hour = (float)(tm.tm_hour % 12) + min / 60.0f;

    /* Face and marks */
    switch (style) {
    case STYLE_CLASSIC:
    case STYLE_ROMAN: {
        disc(layer, cx, cy, (int32_t)R, face, style == STYLE_ROMAN ? 3 : 6, ink, LV_OPA_COVER);
        if (style == STYLE_ROMAN) {
            disc(layer, cx, cy, (int32_t)(R - 10), face, 2, ink, LV_OPA_TRANSP);
        }
        for (int i = 0; i < 60; i++) {
            const bool h = i % 5 == 0;
            int32_t x1, y1, x2, y2;
            polar(cx, cy, i / 60.0f, R - (style == STYLE_ROMAN ? 14 : 10), &x1, &y1);
            polar(cx, cy, i / 60.0f, R - (style == STYLE_ROMAN ? 14 : 10) - (h ? 16 : 7), &x2, &y2);
            line(layer, x1, y1, x2, y2, h ? 4 : 2, h ? ink : muted, false);
        }
        static const char *const roman[] = { "XII", "I", "II", "III", "IIII", "V", "VI", "VII", "VIII", "IX", "X",
                                             "XI" };
        const lv_font_t *f = style == STYLE_ROMAN ? ui_font(UI_SERIF, UI_REGULAR, (int)(R * 0.17f))
                                                  : ui_font(t->family, UI_BOLD, (int)(R * 0.2f));
        for (int i = 0; i < 12; i++) {
            char num[6];
            if (style == STYLE_ROMAN) {
                snprintf(num, sizeof(num), "%s", roman[i]);
            } else {
                snprintf(num, sizeof(num), "%d", i ? i : 12);
            }
            int32_t x, y;
            polar(cx, cy, i / 12.0f, R * (style == STYLE_ROMAN ? 0.64f : 0.66f), &x, &y);
            text(layer, x, y, num, f, ink);
        }
        break;
    }
    case STYLE_STATION:
        disc(layer, cx, cy, (int32_t)R, face, 4, muted, LV_OPA_COVER);
        for (int i = 0; i < 60; i++) {
            const bool h = i % 5 == 0;
            int32_t x1, y1, x2, y2;
            polar(cx, cy, i / 60.0f, R - 8, &x1, &y1);
            polar(cx, cy, i / 60.0f, R - 8 - (h ? R * 0.24f : R * 0.07f), &x2, &y2);
            line(layer, x1, y1, x2, y2, h ? (int32_t)(R * 0.07f) : 3, ink, false);
        }
        break;
    case STYLE_MINIMAL:
        for (int i = 0; i < 12; i++) {
            int32_t x1, y1, x2, y2;
            polar(cx, cy, i / 12.0f, R, &x1, &y1);
            polar(cx, cy, i / 12.0f, R - (i % 3 == 0 ? 26 : 14), &x2, &y2);
            line(layer, x1, y1, x2, y2, i % 3 == 0 ? 5 : 3, i % 3 == 0 ? ink : muted, true);
        }
        break;
    case STYLE_DOTS:
    default:
        disc(layer, cx, cy, (int32_t)R, face, 0, face, LV_OPA_COVER);
        for (int i = 0; i < 12; i++) {
            int32_t x, y;
            polar(cx, cy, i / 12.0f, R - 22, &x, &y);
            disc(layer, x, y, i % 3 == 0 ? 9 : 5, i % 3 == 0 ? accent : muted, 0, accent, LV_OPA_COVER);
        }
        break;
    }

    /* Date window at three o'clock */
    if (c->date && style != STYLE_STATION) {
        char d[4];
        snprintf(d, sizeof(d), "%d", tm.tm_mday);
        const int32_t x = cx + (int32_t)(R * 0.40f), w = (int32_t)(R * 0.13f), h = (int32_t)(R * 0.1f);
        lv_draw_rect_dsc_t r;
        lv_draw_rect_dsc_init(&r);
        r.radius = 6;
        r.bg_color = col(t->card);
        r.border_width = 2;
        r.border_color = muted;
        const lv_area_t box = { x - w, cy - h, x + w, cy + h };
        lv_draw_rect(layer, &r, &box);
        text(layer, x, cy, d, ui_font(t->family, UI_BOLD, (int)(R * 0.13f)), ink);
    }

    /* Hands */
    switch (style) {
    case STYLE_STATION: {
        hand(layer, cx, cy, hour / 12.0f, R * 0.55f, R * 0.16f, (int32_t)(R * 0.085f), ink, false);
        hand(layer, cx, cy, min / 60.0f, R * 0.84f, R * 0.18f, (int32_t)(R * 0.065f), ink, false);
        if (c->seconds) {
            const lv_color_t red = col(0xD7261E);
            hand(layer, cx, cy, sec / 60.0f, R * 0.58f, R * 0.26f, 4, red, false);
            int32_t x, y;
            polar(cx, cy, sec / 60.0f, R * 0.58f, &x, &y);
            disc(layer, x, y, (int32_t)(R * 0.09f), red, 0, red, LV_OPA_COVER);
            disc(layer, cx, cy, 6, red, 0, red, LV_OPA_COVER);
        }
        break;
    }
    case STYLE_MINIMAL:
        hand(layer, cx, cy, hour / 12.0f, R * 0.52f, 0, 7, ink, true);
        hand(layer, cx, cy, min / 60.0f, R * 0.82f, 0, 5, ink, true);
        if (c->seconds) {
            hand(layer, cx, cy, sec / 60.0f, R * 0.88f, R * 0.14f, 2, accent, true);
        }
        disc(layer, cx, cy, 7, accent, 0, accent, LV_OPA_COVER);
        break;
    case STYLE_DOTS:
        hand(layer, cx, cy, hour / 12.0f, R * 0.5f, 0, 14, ink, true);
        hand(layer, cx, cy, min / 60.0f, R * 0.74f, 0, 10, accent, true);
        if (c->seconds) {
            hand(layer, cx, cy, sec / 60.0f, R * 0.8f, R * 0.12f, 3, muted, true);
        }
        disc(layer, cx, cy, 10, ink, 0, ink, LV_OPA_COVER);
        break;
    case STYLE_ROMAN:
        hand(layer, cx, cy, hour / 12.0f, R * 0.48f, R * 0.1f, 6, ink, true);
        hand(layer, cx, cy, min / 60.0f, R * 0.76f, R * 0.12f, 4, ink, true);
        if (c->seconds) {
            hand(layer, cx, cy, sec / 60.0f, R * 0.82f, R * 0.2f, 2, accent, true);
        }
        disc(layer, cx, cy, 6, ink, 0, ink, LV_OPA_COVER);
        break;
    case STYLE_CLASSIC:
    default:
        hand(layer, cx, cy, hour / 12.0f, R * 0.5f, R * 0.1f, 10, ink, true);
        hand(layer, cx, cy, min / 60.0f, R * 0.78f, R * 0.1f, 7, ink, true);
        if (c->seconds) {
            hand(layer, cx, cy, sec / 60.0f, R * 0.84f, R * 0.2f, 3, accent, true);
        }
        disc(layer, cx, cy, 9, accent, 3, ink, LV_OPA_COVER);
        break;
    }
}

static void draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    settings_read(&s_group, &s_shown);    /* drawn as set now, even before the next tick */
    struct tm tm;
    localtime_r(&s_shown_t, &tm);
    draw_dial(lv_event_get_layer(e), &a, &s_shown, &tm);
}

/* The style choices on the settings sheet: each dial at ten past ten, today. */
static bool draw_choice(const char *key, int value, lv_layer_t *layer, const lv_area_t *a)
{
    if (strcmp(key, "analog.style") != 0) {
        return false;
    }
    if (layer) {
        analog_cfg_t c;
        settings_read(&s_group, &c);
        c.style = (uint8_t)value;
        const time_t now = ui_time();
        struct tm tm;
        localtime_r(&now, &tm);
        tm.tm_hour = 10;
        tm.tm_min = 9;
        tm.tm_sec = 36;
        draw_dial(layer, a, &c, &tm);
    }
    return true;
}

/* ================================================================== Widget == */

static lv_obj_t *analog_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_dial = ui_box(card);
    lv_obj_set_size(s_dial, lv_pct(100), lv_pct(100));
    lv_obj_add_event_cb(s_dial, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    settings_read(&s_group, &s_shown);
    s_shown_t = ui_time();
    return card;
}

/* Redraw when the second (or, without a second hand, the minute) or a setting changed. */
static void analog_tick(void)
{
    if (!s_dial) {
        return;
    }
    analog_cfg_t c;
    settings_read(&s_group, &c);
    const time_t now = ui_time();
    const bool changed = memcmp(&c, &s_shown, sizeof(c)) != 0;
    if (changed || (c.seconds ? now != s_shown_t : now / 60 != s_shown_t / 60)) {
        s_shown = c;
        s_shown_t = now;
        lv_obj_invalidate(s_dial);
    }
}

static void analog_update(const char *topic, const void *data)
{
    if (strcmp(topic, "time") == 0 || strcmp(topic, "theme") == 0) {
        s_shown_t = ui_time();
        if (s_dial) {
            lv_obj_invalidate(s_dial);
        }
    }
}

static const ui_widget_t s_widget = {
    .name = "analog",
    .title = "Analogue clock",
    .description = "A dial clock in several styles",
    .order = 12,
    .weight = 24,
    .min_w = 400,
    .default_off = true,
    .create = analog_create,
    .update = analog_update,
    .tick = analog_tick,
    .settings = &s_page,
};
UI_WIDGET_REGISTER(s_widget)
