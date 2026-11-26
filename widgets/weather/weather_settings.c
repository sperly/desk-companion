/*
 * Weather settings: the weather.* group, the card on the Settings screen and the place
 * picker sheet (search with an on-screen keyboard that has å ä ö, then tap a result).
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "settings.h"
#include "ui_widget.h"
#include "weather.h"

static const char *TAG = "weather";

/* ================================================================ Settings == */

static weather_cfg_t s_cfg;
static const char *const s_units_names[] = { [WEATHER_METRIC] = "metric", [WEATHER_IMPERIAL] = "imperial" };

/* NVS keys are the ones used before settings moved here, so stored values survive. */
static const setting_def_t s_defs[] = {
    { .key = "weather.location", .label = "Place", .help = "City name, e.g. Stockholm", .type = SETTING_STR,
      .min = 1, .max = WEATHER_LOCATION_MAX - 1, .def_str = "Stockholm", .nvs_key = "wx_loc",
      SETTING_FIELD(weather_cfg_t, location) },
    { .key = "weather.country", .label = "Country",
      .help = "Country filter for place search, 2-letter code e.g. SE (empty = worldwide)", .type = SETTING_STR,
      .max = 2, .def_str = "SE", .nvs_key = "wx_country", SETTING_FIELD(weather_cfg_t, country) },
    { .key = "weather.coords", .label = "Position", .flags = SETTING_HIDDEN,
      .help = "Exact position of the picked place (set by 'weather pick')", .type = SETTING_STR,
      .max = WEATHER_COORDS_MAX - 1, .nvs_key = "wx_coords", SETTING_FIELD(weather_cfg_t, coords) },
    { .key = "weather.units", .label = "Units", .help = "Temperature and wind units", .type = SETTING_ENUM,
      .max = WEATHER_IMPERIAL, .enum_names = s_units_names, .def_int = WEATHER_METRIC, .nvs_key = "wx_units",
      SETTING_FIELD(weather_cfg_t, units) },
    { .key = "weather.refresh_min", .label = "Update every", .unit = " min",
      .help = "Weather refresh interval in minutes", .type = SETTING_INT, .min = 5, .max = 240, .step = 5,
      .def_int = 15, .nvs_key = "wx_refresh", SETTING_FIELD(weather_cfg_t, refresh_min) },
};

static const settings_group_t s_group = SETTINGS_GROUP("weather", "Weather", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

void weather_settings(weather_cfg_t *out)
{
    settings_read(&s_group, out);
}

/* ============================================================ Settings card == */

static bool page_summary(char *value, size_t n)
{
    weather_cfg_t cfg;
    weather_settings(&cfg);
    snprintf(value, n, "%s", cfg.location[0] ? cfg.location : "Not set");
    return true;
}

const ui_settings_page_t weather_settings_page = {
    .group = "weather",
    .title = "WEATHER LOCATION",
    .summary = page_summary,
    .button = "Change place",
    .open = weather_sheet_open,
};

/* ============================================================ Place picker == */

#define QUERY_MAX 64
#define KB_X      820

static lv_obj_t *s_sheet, *s_ta, *s_status, *s_results;
static weather_place_t s_places[WEATHER_SEARCH_MAX];
static size_t s_place_n;
static bool s_searching;

static void start_search(void);
static void pick_cb(lv_event_t *e);

static void set_status(const char *text)
{
    lv_label_set_text(s_status, text);
}

/* "Göteborg, Västra Götaland, Sweden". Always with the country, so similar names can be told apart. */
static void place_text(const weather_place_t *p, char *out, size_t n)
{
    size_t k = (size_t)snprintf(out, n, "%s", p->name);
    if (p->region[0] && strcmp(p->region, p->name) != 0 && k < n) {
        k += (size_t)snprintf(out + k, n - k, ", %s", p->region);
    }
    if (p->country[0] && k < n) {
        snprintf(out + k, n - k, ", %s", p->country);
    }
}

/* With the LVGL lock held. */
static void show_results(bool ok, const weather_place_t *places, size_t count)
{
    lv_obj_clean(s_results);
    s_place_n = 0;
    if (!ok) {
        set_status("Search failed. Check the Wi-Fi connection and try again.");
        return;
    }
    if (count > WEATHER_SEARCH_MAX) {
        count = WEATHER_SEARCH_MAX;
    }
    memcpy(s_places, places, count * sizeof(s_places[0]));
    s_place_n = count;
    if (count == 0) {
        set_status("No places found. Check the spelling.");
        return;
    }
    set_status("Tap a place");

    for (size_t i = 0; i < count; i++) {
        char label[120];
        place_text(&s_places[i], label, sizeof(label));
        lv_obj_t *b = ui_button(s_results, lv_pct(100), 56, &g_st.btn);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(b, 20, 0);
        ui_one_line(b, &g_st.text, label);
        lv_obj_add_event_cb(b, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

/* The search runs in its own task because the HTTPS request blocks for seconds. */
static void search_task(void *arg)
{
    char *query = arg;
    weather_place_t *places = calloc(WEATHER_SEARCH_MAX, sizeof(*places));
    size_t n = 0;
    const esp_err_t err = places ? weather_search(query, places, WEATHER_SEARCH_MAX, &n) : ESP_ERR_NO_MEM;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "place search '%s' failed: %s", query, esp_err_to_name(err));
    }
    if (ui_lock()) {
        show_results(err == ESP_OK, places, n);
        s_searching = false;
        ui_unlock();
    }
    free(places);
    free(query);
    vTaskDelete(NULL);
}

static void start_search(void)
{
    char q[QUERY_MAX];
    snprintf(q, sizeof(q), "%s", lv_textarea_get_text(s_ta));
    char *s = q;
    while (*s == ' ') s++;
    memmove(q, s, strlen(s) + 1);
    size_t l = strlen(q);
    while (l > 0 && q[l - 1] == ' ') q[--l] = '\0';

    if (strlen(q) < 2) {
        set_status("Type at least two letters.");
        return;
    }
    if (s_searching) {
        return;
    }
    lv_obj_clean(s_results);
    set_status("Searching...");
    char *job = strdup(q);
    if (!job || xTaskCreate(search_task, "wx_search", 10240, job, 2, NULL) != pdPASS) {
        free(job);
        show_results(false, NULL, 0);
        return;
    }
    s_searching = true;
}

static void pick_cb(lv_event_t *e)
{
    const size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
    if (i >= s_place_n) {
        return;
    }
    weather_select(&s_places[i]);
    ui_settings_open();
}

/* Keyboard keys: letters insert their text, "Del" deletes, "Search" starts the search. */
static void key_cb(lv_event_t *e)
{
    lv_obj_t *kb = lv_event_get_target(e);
    const uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    const char *t = id == LV_BUTTONMATRIX_BUTTON_NONE ? NULL : lv_buttonmatrix_get_button_text(kb, id);
    if (!t) {
        return;
    }
    if (strcmp(t, "Del") == 0) {
        lv_textarea_delete_char(s_ta);
    } else if (strcmp(t, "Search") == 0) {
        start_search();
    } else {
        lv_textarea_add_text(s_ta, t);
    }
}

static void search_cb(lv_event_t *e)
{
    (void)e;
    start_search();
}

static void build_sheet(void)
{
    const int32_t m = UI_SHEET_MARGIN;
    s_sheet = ui_sheet_create("FIND A PLACE");

    s_ta = ui_text_field(s_sheet);
    lv_obj_set_pos(s_ta, m, 108);
    lv_obj_set_size(s_ta, 640, 64);
    lv_textarea_set_placeholder_text(s_ta, "City or town");

    lv_obj_t *go = ui_button(s_sheet, 120, 64, &g_st.btn_primary);
    lv_obj_set_pos(go, 700, 108);
    ui_icon(go, &g_st.btn_primary_icon, false, IC_SEARCH);
    lv_obj_add_event_cb(go, search_cb, LV_EVENT_CLICKED, NULL);

    s_status = ui_one_line(s_sheet, &g_st.small_muted, "");
    lv_obj_set_pos(s_status, m, 192);
    lv_obj_set_width(s_status, 760);

    s_results = ui_box(s_sheet);
    lv_obj_add_flag(s_results, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scrollbar_mode(s_results, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_style(s_results, &g_st.divider, LV_PART_SCROLLBAR);
    lv_obj_set_pos(s_results, m, 228);
    lv_obj_set_size(s_results, 760, 228);
    lv_obj_set_flex_flow(s_results, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(s_results, 8, 0);

    /* On-screen keyboard. Rows are 11 units wide: Del is 2, the space bar 8, Search 3. */
    static const char *const KB_MAP[] = {
        "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "å", "\n",
        "a", "s", "d", "f", "g", "h", "j", "k", "l", "ö", "ä", "\n",
        "z", "x", "c", "v", "b", "n", "m", "-", ".", "Del", "\n",
        " ", "Search", "",
    };
    lv_obj_t *kb = lv_buttonmatrix_create(s_sheet);
    lv_obj_set_pos(kb, KB_X, m);
    lv_obj_set_size(kb, 1920 - KB_X - m, 480 - 2 * m);
    lv_buttonmatrix_set_map(kb, KB_MAP);
    lv_buttonmatrix_set_button_width(kb, 31, 2);      /* Del */
    lv_buttonmatrix_set_button_width(kb, 32, 8);      /* space */
    lv_buttonmatrix_set_button_width(kb, 33, 3);      /* Search */
    ui_keyboard_style(kb);
    lv_obj_add_event_cb(kb, key_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

/* Settings card button. Also used by the preview with a query typed in already. */
void weather_sheet_open(void)
{
    if (!s_sheet) {
        build_sheet();
    }
    lv_obj_clean(s_results);
    set_status("Type a city, then tap search.");
    ui_sheet_open(s_sheet);
}

/* For the simulator's screenshots: the sheet with a search already run. */
void weather_sheet_preview(const char *query, const weather_place_t *places, size_t count)
{
    if (!s_sheet) {
        return;
    }
    lv_textarea_set_text(s_ta, query);
    show_results(true, places, count);
}
