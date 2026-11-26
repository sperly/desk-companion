/*
 * World clock settings: worldclock.city1..3, and the Settings card with a sheet of
 * three rollers, one per city. A change is saved at once.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "settings.h"
#include "ui_widget.h"
#include "worldclock.h"

/* ================================================================ Settings == */

static worldclock_cfg_t s_cfg;

/* max and the defaults are filled in from the city list before the group registers. */
static setting_def_t s_defs[] = {
    { .key = "worldclock.city1", .label = "City 1", .help = "First city", .type = SETTING_ENUM,
      .nvs_key = "wc_city1", SETTING_FIELD(worldclock_cfg_t, city[0]) },
    { .key = "worldclock.city2", .label = "City 2", .help = "Second city", .type = SETTING_ENUM,
      .nvs_key = "wc_city2", SETTING_FIELD(worldclock_cfg_t, city[1]) },
    { .key = "worldclock.city3", .label = "City 3", .help = "Third city", .type = SETTING_ENUM,
      .nvs_key = "wc_city3", SETTING_FIELD(worldclock_cfg_t, city[2]) },
};

static int city_index(const char *name)
{
    for (int i = 0; i < worldclock_city_count; i++) {
        if (strcmp(worldclock_cities[i].name, name) == 0) {
            return i;
        }
    }
    return 0;
}

static const settings_group_t s_group = SETTINGS_GROUP("worldclock", "World clock", s_cfg, s_defs);

/* Not SETTINGS_REGISTER: the range, names and defaults come from the city list first. */
static void __attribute__((constructor)) register_settings(void)
{
    static const char *const defaults[WORLDCLOCK_SLOTS] = { "New York", "London", "Tokyo" };
    worldclock_names_fill();
    for (int i = 0; i < WORLDCLOCK_SLOTS; i++) {
        s_defs[i].max = worldclock_city_count - 1;
        s_defs[i].enum_names = worldclock_city_names;
        s_defs[i].def_int = city_index(defaults[i]);
    }
    settings_register(&s_group);
}

void worldclock_settings(worldclock_cfg_t *out)
{
    settings_read(&s_group, out);
}

/* ============================================================ Settings card == */

static void open_sheet(void);

static bool page_summary(char *value, size_t n)
{
    worldclock_cfg_t c;
    worldclock_settings(&c);
    snprintf(value, n, "%s, %s, %s", worldclock_cities[c.city[0]].name, worldclock_cities[c.city[1]].name,
             worldclock_cities[c.city[2]].name);
    return true;
}

const ui_settings_page_t worldclock_settings_page = {
    .group = "worldclock",
    .title = "WORLD CLOCK",
    .summary = page_summary,
    .button = "Choose cities",
    .open = open_sheet,
};

/* ================================================================== Sheet == */

#define COL_W  600
#define ROLL_H 276

static lv_obj_t *s_sheet, *s_roller[WORLDCLOCK_SLOTS];

static void roller_cb(lv_event_t *e)
{
    const int slot = (int)(intptr_t)lv_event_get_user_data(e);
    const uint32_t sel = lv_roller_get_selected(lv_event_get_target(e));
    if ((int)sel < worldclock_city_count) {
        settings_set_value(s_defs[slot].key, worldclock_cities[sel].name);
    }
}

static void build_sheet(void)
{
    s_sheet = ui_sheet_create("WORLD CLOCK");

    size_t len = 1;
    for (int i = 0; i < worldclock_city_count; i++) {
        len += strlen(worldclock_cities[i].name) + 1;
    }
    char *opts = malloc(len);
    if (!opts) {
        return;
    }
    opts[0] = '\0';
    for (int i = 0; i < worldclock_city_count; i++) {
        strcat(opts, worldclock_cities[i].name);
        if (i + 1 < worldclock_city_count) {
            strcat(opts, "\n");
        }
    }

    for (int i = 0; i < WORLDCLOCK_SLOTS; i++) {
        const int32_t x = UI_SHEET_MARGIN + i * (COL_W + UI_SHEET_MARGIN);
        char cap[16];
        snprintf(cap, sizeof(cap), "CITY %d", i + 1);
        lv_obj_t *l = ui_label(s_sheet, &g_st.heading, cap);
        lv_obj_set_pos(l, x, 112);

        lv_obj_t *r = lv_roller_create(s_sheet);
        lv_roller_set_options(r, opts, LV_ROLLER_MODE_NORMAL);  /* copies the text */
        lv_obj_remove_style_all(r);
        lv_obj_set_pos(r, x, 148);
        lv_obj_set_size(r, COL_W, ROLL_H);
        lv_obj_add_style(r, &g_st.card, LV_PART_MAIN);
        lv_obj_add_style(r, &g_st.text, LV_PART_MAIN);
        lv_obj_set_style_text_line_space(r, 26, LV_PART_MAIN);
        lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_set_style_pad_ver(r, 0, LV_PART_MAIN);
        lv_obj_set_style_anim_duration(r, 200, LV_PART_MAIN);
        lv_obj_add_style(r, &g_st.btn_primary, LV_PART_SELECTED);
        lv_obj_add_style(r, &g_st.badge_text, LV_PART_SELECTED);
        lv_obj_add_event_cb(r, roller_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
        s_roller[i] = r;
    }
    free(opts);

    lv_obj_t *note = ui_label(s_sheet, &g_st.small_muted, "Turn a wheel to pick a city. Changes are saved at once.");
    lv_obj_set_pos(note, UI_SHEET_MARGIN, 148 + ROLL_H + 12);
}

static void open_sheet(void)
{
    if (!s_sheet) {
        build_sheet();
    }
    worldclock_cfg_t c;
    worldclock_settings(&c);
    for (int i = 0; i < WORLDCLOCK_SLOTS; i++) {
        if (s_roller[i]) {
            lv_roller_set_selected(s_roller[i], c.city[i], LV_ANIM_OFF);
        }
    }
    ui_sheet_open(s_sheet);
}
