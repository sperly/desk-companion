/*
 * Aurora's sheet (Settings > Theme > Aurora, while Aurora is the theme): its six colours,
 * how see-through its cards are, and its background image.
 *
 *   left    the colours; tap one to change it
 *   middle  for the chosen colour: ready colours, "Default", and hue, saturation and
 *           brightness sliders. A slider shows the colour while it moves and saves it
 *           when let go.
 *   right   the glass (0 % solid cards, 100 % none), and the background image
 *
 * Everything is saved to ui.aurora.* (ui_theme.c reads them); the device's listener then
 * restyles the UI, this sheet included, and calls ui_aurora_refresh() through
 * ui_settings_refresh().
 */

#include <stdio.h>
#include <string.h>

#include "ui_internal.h"

#define SCREEN_W     1920
#define SCREEN_H     480
#define MARGIN       UI_SHEET_MARGIN
#define BODY_TOP     (MARGIN + 84)
#define GAP          16
#define LIST_W       540
#define SIDE_W       440
#define ROW_H        46
#define SWATCH       48
#define SLIDER_W     620
#define SLIDER_H     30
#define GLASS_STEP   5

#define C(x) lv_color_hex(x)

/* Ready colours: light, dark and Aurora's own, then the rainbow. */
static const uint32_t READY[] = {
    0xFFFFFF, 0xC8C8D8, 0x1A1A24, 0x09123A, 0x3A1257, 0xFF5C7A,
    0xFFA040, 0xFFE45C, 0x45E08C, 0x7CF5D2, 0x5AA9FF, 0xFF7AC8,
};
#define READY_N ((int)(sizeof(READY) / sizeof(READY[0])))

static lv_obj_t *s_sheet;
static struct {
    lv_obj_t *btn, *swatch, *hex;
} s_rows[UI_AURORA_COLORS];
static lv_obj_t *s_hue, *s_sat, *s_val;
static lv_obj_t *s_glass_value, *s_glass_bar, *s_bg_value;
static lv_obj_t *s_pick_title;
static lv_image_dsc_t s_hue_img;
static int s_sel;
static float s_h, s_s, s_v;             /* the chosen colour as the sliders show it */
static bool s_dragging;

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *panel(lv_obj_t *parent, int32_t w)
{
    lv_obj_t *c = ui_card_create(parent);
    lv_obj_set_style_pad_all(c, 16, 0);
    lv_obj_set_style_pad_row(c, 10, 0);
    if (w) {
        lv_obj_set_width(c, w);
    } else {
        lv_obj_set_flex_grow(c, 1);
    }
    return c;
}

/* ---------------------------------------------------------------- Saving --- */

/* As designed is saved as "", so that a later change of the design shows. */
static void save_color(int which, uint32_t c)
{
    char v[8] = "";
    if (c != ui_aurora_default(which)) {
        snprintf(v, sizeof(v), "#%06X", (unsigned)(c & 0xFFFFFF));
    }
    settings_set_value(ui_aurora_key(which), v);
}

static uint32_t slider_color(void)
{
    return ui_color_hsv(s_h, s_s, s_v);
}

/* --------------------------------------------------------------- Picking --- */

static void sliders_paint(void)
{
    lv_obj_set_style_bg_color(s_sat, C(ui_color_hsv(s_h, 0, s_v)), 0);
    lv_obj_set_style_bg_grad_color(s_sat, C(ui_color_hsv(s_h, 1, s_v)), 0);
    lv_obj_set_style_bg_color(s_val, C(0x000000), 0);
    lv_obj_set_style_bg_grad_color(s_val, C(ui_color_hsv(s_h, s_s, 1)), 0);
}

static void sliders_set(uint32_t c)
{
    float h, s, v;
    ui_color_to_hsv(c, &h, &s, &v);
    if (s > 0 && v > 0) {
        s_h = h;                        /* a grey has no hue: keep the last one */
    }
    s_s = s;
    s_v = v;
    lv_slider_set_value(s_hue, (int32_t)(s_h + 0.5f) % 360, LV_ANIM_OFF);
    lv_slider_set_value(s_sat, (int32_t)(s_s * 100 + 0.5f), LV_ANIM_OFF);
    lv_slider_set_value(s_val, (int32_t)(s_v * 100 + 0.5f), LV_ANIM_OFF);
    sliders_paint();
}

static void row_show(int i, uint32_t c)
{
    char hex[8];
    snprintf(hex, sizeof(hex), "#%06X", (unsigned)(c & 0xFFFFFF));
    lv_obj_set_style_bg_color(s_rows[i].swatch, C(c), 0);
    lv_label_set_text(s_rows[i].hex, hex);
}

static void slider_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_VALUE_CHANGED) {
        s_dragging = true;
        s_h = (float)lv_slider_get_value(s_hue);
        s_s = lv_slider_get_value(s_sat) / 100.0f;
        s_v = lv_slider_get_value(s_val) / 100.0f;
        sliders_paint();
        row_show(s_sel, slider_color());
    } else if (code == LV_EVENT_RELEASED && s_dragging) {
        s_dragging = false;
        save_color(s_sel, slider_color());
    }
}

static void ready_cb(lv_event_t *e)
{
    const int k = (int)(intptr_t)lv_event_get_user_data(e);
    save_color(s_sel, k < 0 ? ui_aurora_default(s_sel) : READY[k]);
}

static void row_cb(lv_event_t *e)
{
    s_sel = (int)(intptr_t)lv_event_get_user_data(e);
    ui_aurora_refresh();
}

/* The hue slider's track: the rainbow, drawn once. */
static void hue_track(lv_obj_t *parent)
{
    const int w = SLIDER_W, h = SLIDER_H;
    uint16_t *px = lv_malloc((size_t)w * h * sizeof(uint16_t));
    if (px) {
        for (int x = 0; x < w; x++) {
            const uint32_t c = ui_color_hsv(360.0f * x / (w - 1), 1, 1);
            px[x] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c & 0xFF) >> 3));
        }
        for (int y = 1; y < h; y++) {
            memcpy(px + (size_t)y * w, px, (size_t)w * sizeof(uint16_t));
        }
        s_hue_img = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = w, .h = h,
                        .stride = w * sizeof(uint16_t) },
            .data_size = (uint32_t)w * h * sizeof(uint16_t),
            .data = (const uint8_t *)px,
        };
        lv_obj_t *img = lv_image_create(parent);
        lv_image_set_src(img, &s_hue_img);
        lv_obj_center(img);
    }
}

static lv_obj_t *slider(lv_obj_t *parent, const char *name, int32_t max, bool rainbow)
{
    lv_obj_t *row = ui_row(parent);
    lv_obj_set_style_pad_gap(row, 16, 0);
    lv_obj_set_height(row, SLIDER_H + 24);
    lv_obj_t *l = ui_label(row, &g_st.text_muted, name);
    lv_obj_set_flex_grow(l, 1);

    /* The track sits in a box that rounds the rainbow's corners. */
    lv_obj_t *track = box(row);
    lv_obj_set_size(track, SLIDER_W, SLIDER_H);
    lv_obj_set_style_radius(track, 8, 0);
    lv_obj_set_style_clip_corner(track, true, 0);
    lv_obj_add_flag(track, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    if (rainbow) {
        hue_track(track);
    }

    lv_obj_t *s = lv_slider_create(track);
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, SLIDER_W, SLIDER_H);
    lv_obj_center(s);
    lv_slider_set_range(s, 0, max);
    lv_obj_set_style_radius(s, 8, 0);
    lv_obj_set_style_bg_opa(s, rainbow ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(s, LV_GRAD_DIR_HOR, 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, C(0xFFFFFF), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_border_color(s, C(0x000000), LV_PART_KNOB);
    lv_obj_set_style_border_opa(s, 140, LV_PART_KNOB);
    lv_obj_set_style_border_width(s, 3, LV_PART_KNOB);
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 8, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s, 12);
    lv_obj_add_event_cb(s, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s, slider_cb, LV_EVENT_RELEASED, NULL);
    return s;
}

/* ------------------------------------------------------- Glass and image --- */

static void glass_cb(lv_event_t *e)
{
    int v = ui_aurora_glass() + (int)(intptr_t)lv_event_get_user_data(e);
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    char text[8];
    snprintf(text, sizeof(text), "%d", v);
    settings_set_value("ui.aurora.glass", text);
}

static void image_cb(lv_event_t *e)
{
    (void)e;
    ui_backgrounds_open_from(s_sheet);
}

static void reset_cb(lv_event_t *e)
{
    (void)e;
    ui_aurora_hold(true);               /* one restyle for all of them */
    for (int i = 0; i < UI_AURORA_COLORS; i++) {
        settings_unset(ui_aurora_key(i));
    }
    settings_unset("ui.aurora.glass");
    ui_aurora_hold(false);
}

static lv_obj_t *symbol_button(lv_obj_t *parent, const char *text, int delta)
{
    lv_obj_t *b = ui_button(parent, 64, 64, &g_st.btn);
    lv_obj_t *l = ui_label(b, &g_st.text_strong, text);
    lv_obj_set_style_text_font(l, ui_font(UI_SANS, UI_BOLD, 44), 0);
    lv_obj_add_event_cb(b, glass_cb, LV_EVENT_CLICKED, (void *)(intptr_t)delta);
    return b;
}

/* ----------------------------------------------------------------- Sheet --- */

static void build(void)
{
    s_sheet = ui_sheet_create("AURORA");

    lv_obj_t *reset = ui_button(s_sheet, 240, 64, &g_st.btn);
    lv_obj_set_pos(reset, SCREEN_W - MARGIN - 240, MARGIN);
    ui_label(reset, &g_st.text_strong, "Reset all");
    lv_obj_add_event_cb(reset, reset_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *body = ui_row(s_sheet);
    lv_obj_set_pos(body, MARGIN, BODY_TOP);
    lv_obj_set_size(body, SCREEN_W - 2 * MARGIN, SCREEN_H - BODY_TOP - MARGIN);
    lv_obj_set_style_pad_gap(body, GAP, 0);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    /* Colours */
    lv_obj_t *list = panel(body, LIST_W);
    lv_obj_set_style_pad_row(list, 6, 0);
    for (int i = 0; i < UI_AURORA_COLORS; i++) {
        lv_obj_t *b = ui_button(list, lv_pct(100), ROW_H, &g_st.btn);
        lv_obj_set_style_radius(b, 14, 0);
        lv_obj_set_style_pad_hor(b, 12, 0);
        lv_obj_set_style_pad_gap(b, 14, 0);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(b, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *sw = box(b);
        lv_obj_set_size(sw, 30, 30);
        lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(sw, 2, 0);
        lv_obj_set_style_border_color(sw, C(0xFFFFFF), 0);
        lv_obj_set_style_border_opa(sw, 90, 0);
        lv_obj_t *name = ui_label(b, &g_st.text_strong, ui_aurora_label(i));
        lv_obj_set_flex_grow(name, 1);
        s_rows[i].hex = ui_label(b, &g_st.text_muted, "");
        s_rows[i].btn = b;
        s_rows[i].swatch = sw;
    }

    /* Picker */
    lv_obj_t *pick = panel(body, 0);
    s_pick_title = ui_label(pick, &g_st.heading, "");
    lv_obj_t *ready = ui_row(pick);
    lv_obj_set_style_pad_gap(ready, 9, 0);
    lv_obj_set_height(ready, SWATCH + 8);
    for (int k = 0; k < READY_N; k++) {
        lv_obj_t *b = ui_button(ready, SWATCH, SWATCH, &g_st.btn);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(b, C(READY[k]), 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, C(0xFFFFFF), 0);
        lv_obj_set_style_border_opa(b, 90, 0);
        lv_obj_add_event_cb(b, ready_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    }
    lv_obj_t *def = ui_button(ready, 130, SWATCH, &g_st.btn);
    ui_label(def, &g_st.small_strong, "Default");
    lv_obj_add_event_cb(def, ready_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);

    s_hue = slider(pick, "Hue", 359, true);
    s_sat = slider(pick, "Saturation", 100, false);
    s_val = slider(pick, "Brightness", 100, false);

    /* Glass and background image */
    lv_obj_t *side = panel(body, SIDE_W);
    lv_obj_t *head = ui_row(side);
    ui_label(head, &g_st.heading, "GLASS");
    lv_obj_t *gap = box(head);
    lv_obj_set_flex_grow(gap, 1);
    lv_obj_set_height(gap, 1);
    s_glass_value = ui_label(head, &g_st.text_strong, "");

    lv_obj_t *ctl = ui_row(side);
    lv_obj_set_style_pad_gap(ctl, 14, 0);
    symbol_button(ctl, "-", -GLASS_STEP);
    s_glass_bar = lv_bar_create(ctl);
    lv_obj_remove_style_all(s_glass_bar);
    lv_obj_set_flex_grow(s_glass_bar, 1);
    lv_obj_set_height(s_glass_bar, 22);
    lv_bar_set_range(s_glass_bar, 0, 100);
    lv_obj_add_style(s_glass_bar, &g_st.bar_bg, LV_PART_MAIN);
    lv_obj_add_style(s_glass_bar, &g_st.bar_ind, LV_PART_INDICATOR);
    symbol_button(ctl, "+", GLASS_STEP);

    lv_obj_t *spacer = box(side);
    lv_obj_set_size(spacer, 1, 12);
    ui_label(side, &g_st.heading, "BACKGROUND IMAGE");
    lv_obj_t *img = ui_button(side, lv_pct(100), 64, &g_st.btn);
    lv_obj_set_style_radius(img, 16, 0);
    lv_obj_set_style_pad_hor(img, 18, 0);
    lv_obj_add_event_cb(img, image_cb, LV_EVENT_CLICKED, NULL);
    s_bg_value = ui_one_line(img, &g_st.text_strong, "");
    lv_obj_t *hint = ui_label(side, &g_st.small_muted, "An image takes the place of the gradient.");
    lv_obj_set_width(hint, lv_pct(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
}

void ui_aurora_refresh(void)
{
    if (!s_sheet || s_dragging) {
        return;
    }
    const uint32_t accent = ui_theme_current()->accent;
    for (int i = 0; i < UI_AURORA_COLORS; i++) {
        row_show(i, ui_aurora_color(i));
        lv_obj_set_style_border_width(s_rows[i].btn, i == s_sel ? 4 : 0, 0);
        lv_obj_set_style_border_color(s_rows[i].btn, C(accent), 0);
    }
    char title[48];
    snprintf(title, sizeof(title), "%s", ui_aurora_label(s_sel));
    for (char *c = title; *c; c++) {
        *c = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
    }
    lv_label_set_text(s_pick_title, title);
    sliders_set(ui_aurora_color(s_sel));

    const int g = ui_aurora_glass();
    char text[16];
    snprintf(text, sizeof(text), "%d %%", g);
    lv_label_set_text(s_glass_value, text);
    lv_bar_set_value(s_glass_bar, g, LV_ANIM_OFF);

    char bg[UI_BG_NAME_MAX];
    ui_background_get(ui_aurora_theme(), bg, sizeof(bg));
    lv_label_set_text(s_bg_value, bg[0] ? bg : "None");
}

void ui_aurora_open(void)
{
    if (!s_sheet) {
        build();
    }
    ui_aurora_refresh();
    ui_sheet_open(s_sheet);
}
