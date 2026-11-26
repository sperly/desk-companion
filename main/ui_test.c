#include <stdio.h>

#include "lvgl.h"
#include "board.h"
#include "ui_test.h"

static lv_obj_t *s_touch_label;
static lv_obj_t *s_dot;

static void screen_touch_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    lv_obj_set_hidden(s_dot, false);
    lv_obj_set_pos(s_dot, p.x - 20, p.y - 20);
    lv_label_set_text_fmt(s_touch_label, "touch x=%d y=%d", (int)p.x, (int)p.y);

    if (lv_event_get_code(e) == LV_EVENT_RELEASED) {
        lv_obj_set_hidden(s_dot, true);
    }
}

static void brightness_cb(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target_obj(e);
    board_backlight_set((uint8_t)lv_slider_get_value(slider));
}

void ui_test_create(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_scrollable(scr, false);

    const int32_t w = lv_display_get_horizontal_resolution(NULL);
    const int32_t h = lv_display_get_vertical_resolution(NULL);

    /* Colour bars across the top half: catches swapped channels and tearing. */
    static const uint32_t colors[] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF, 0xFFFF00, 0x00FFFF, 0xFF00FF, 0x808080 };
    const int n = sizeof(colors) / sizeof(colors[0]);
    for (int i = 0; i < n; i++) {
        lv_obj_t *bar = lv_obj_create(scr);
        lv_obj_remove_style_all(bar);
        lv_obj_set_size(bar, w / n, h / 3);
        lv_obj_set_pos(bar, i * (w / n), 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(colors[i]), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    }

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text_fmt(title, "DeskCompanion bring-up   %dx%d", (int)w, (int)h);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, 0);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 24, -20);

    s_touch_label = lv_label_create(scr);
    lv_label_set_text(s_touch_label, "touch: -");
    lv_obj_set_style_text_color(s_touch_label, lv_color_hex(0x80FF80), 0);
    lv_obj_set_style_text_font(s_touch_label, &lv_font_montserrat_28, 0);
    lv_obj_align(s_touch_label, LV_ALIGN_LEFT_MID, 24, 40);

    lv_obj_t *bl_label = lv_label_create(scr);
    lv_label_set_text(bl_label, "Brightness");
    lv_obj_set_style_text_color(bl_label, lv_color_white(), 0);
    lv_obj_set_style_text_font(bl_label, &lv_font_montserrat_24, 0);
    lv_obj_align(bl_label, LV_ALIGN_BOTTOM_LEFT, 24, -90);

    lv_obj_t *slider = lv_slider_create(scr);
    lv_obj_set_size(slider, w - 96, 28);
    lv_slider_set_range(slider, 5, 100);
    lv_slider_set_value(slider, 60, LV_ANIM_OFF);
    lv_obj_align(slider, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_add_event_cb(slider, brightness_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* Touch marker, follows the finger anywhere on the screen. */
    s_dot = lv_obj_create(scr);
    lv_obj_remove_style_all(s_dot);
    lv_obj_set_size(s_dot, 40, 40);
    lv_obj_set_style_radius(s_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_dot, lv_color_hex(0xFF8000), 0);
    lv_obj_set_style_bg_opa(s_dot, LV_OPA_COVER, 0);
    lv_obj_set_hidden(s_dot, true);
    lv_obj_set_floating(s_dot, true);
    lv_obj_set_clickable(s_dot, false);

    lv_obj_add_event_cb(scr, screen_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(scr, screen_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, screen_touch_cb, LV_EVENT_RELEASED, NULL);
}
