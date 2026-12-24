/*
 * Widget plumbing: registration, data topics, actions, and the card helpers every
 * widget builds with (see ui_widget.h). The widgets themselves are in widgets/.
 */

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "ui_internal.h"

#define MAX_WIDGETS  24
#define MAX_PREVIEWS 32
#define MAX_CORE_PAGES 4

static const char *TAG = "ui_widget";

static const ui_widget_t *s_widgets[MAX_WIDGETS];
static int s_count;
static struct {
    const char *widget;
    ui_preview_fn_t fn;
} s_previews[MAX_PREVIEWS];
static int s_preview_n;
static struct {
    const char *name;
    const ui_settings_page_t *page;
} s_core_pages[MAX_CORE_PAGES];
static int s_core_page_n;

/* ============================================================= Registry == */

/* Runs in constructors: no logging, no allocation. Kept sorted by order, then name. */
void ui_widget_register(const ui_widget_t *w)
{
    if (!w || !w->name || !w->create || s_count >= MAX_WIDGETS || ui_widget_find(w->name) >= 0) {
        return;
    }
    int i = s_count;
    while (i > 0 && (s_widgets[i - 1]->order > w->order ||
                     (s_widgets[i - 1]->order == w->order && strcmp(s_widgets[i - 1]->name, w->name) > 0))) {
        s_widgets[i] = s_widgets[i - 1];
        i--;
    }
    s_widgets[i] = w;
    s_count++;
}

int ui_widget_n(void)
{
    return s_count;
}

const ui_widget_t *ui_widget_at(int idx)
{
    return idx >= 0 && idx < s_count ? s_widgets[idx] : NULL;
}

int ui_widget_find(const char *name)
{
    for (int i = 0; name && i < s_count; i++) {
        if (strcmp(s_widgets[i]->name, name) == 0) {
            return i;
        }
    }
    return -1;
}

void ui_widgets_start(void)
{
    for (int i = 0; i < s_count; i++) {
        if (s_widgets[i]->start) {
            const esp_err_t err = s_widgets[i]->start();
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "%s failed to start: %s", s_widgets[i]->name, esp_err_to_name(err));
            }
        }
    }
}

void ui_widgets_console(void)
{
    for (int i = 0; i < s_count; i++) {
        if (s_widgets[i]->console) {
            s_widgets[i]->console();
        }
    }
}

static bool s_time_pinned;
static time_t s_time_pin;

time_t ui_time(void)
{
    return s_time_pinned ? s_time_pin : time(NULL);
}

void ui_publish(const char *topic, const void *data)
{
    if (strcmp(topic, "time") == 0) {
        s_time_pinned = data != NULL;
        if (data) {
            struct tm tm = *(const struct tm *)data;
            tm.tm_isdst = -1;
            s_time_pin = mktime(&tm);
        }
    }
    for (int i = 0; i < s_count; i++) {
        if (s_widgets[i]->update) {
            s_widgets[i]->update(topic, data);
        }
    }
}

void ui_widgets_tick(void)
{
    for (int i = 0; i < s_count; i++) {
        if (s_widgets[i]->tick) {
            s_widgets[i]->tick();
        }
    }
}

/* ================================================================= Lock == */

bool ui_lock(void)
{
    const ui_host_t *h = ui_host();
    return ui_ready() && h->lock && h->lock();
}

void ui_unlock(void)
{
    const ui_host_t *h = ui_host();
    if (h->unlock) {
        h->unlock();
    }
}

/* ========================================================== Core pages == */

void ui_settings_page_add(const char *name, const ui_settings_page_t *page)
{
    if (!name || !page || s_core_page_n >= MAX_CORE_PAGES) {
        return;
    }
    int i = s_core_page_n++;
    while (i > 0 && s_core_pages[i - 1].page->order > page->order) {   /* sorted by order */
        s_core_pages[i] = s_core_pages[i - 1];
        i--;
    }
    s_core_pages[i].name = name;
    s_core_pages[i].page = page;
}

int ui_core_page_n(void)
{
    return s_core_page_n;
}

const ui_settings_page_t *ui_core_page_at(int idx, const char **name)
{
    if (idx < 0 || idx >= s_core_page_n) {
        return NULL;
    }
    if (name) {
        *name = s_core_pages[idx].name;
    }
    return s_core_pages[idx].page;
}

/* ============================================================= Previews == */

void ui_preview_register(const char *widget, ui_preview_fn_t fn)
{
    if (widget && fn && s_preview_n < MAX_PREVIEWS) {
        s_previews[s_preview_n].widget = widget;
        s_previews[s_preview_n++].fn = fn;
    }
}

void ui_previews_run(ui_preview_step_t step, const char *widget)
{
    for (int i = 0; i < s_preview_n; i++) {
        if (!widget || strcmp(widget, s_previews[i].widget) == 0) {
            s_previews[i].fn(s_previews[i].widget, step);
        }
    }
}

/* ============================================================== Helpers == */

static void plain(lv_obj_t *o)
{
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_CHAIN);
}

lv_obj_t *ui_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    plain(o);
    return o;
}

lv_obj_t *ui_card_create(lv_obj_t *parent)
{
    lv_obj_t *c = ui_box(parent);
    lv_obj_add_style(c, &g_st.card, 0);
    lv_obj_set_height(c, lv_pct(100));
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    return c;
}

lv_obj_t *ui_row(lv_obj_t *parent)
{
    lv_obj_t *r = ui_box(parent);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return r;
}

lv_obj_t *ui_col(lv_obj_t *parent)
{
    lv_obj_t *c = ui_box(parent);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    return c;
}

lv_obj_t *ui_label(lv_obj_t *parent, const lv_style_t *style, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_add_style(l, style, 0);
    lv_label_set_text(l, text ? text : "");
    return l;
}

/* Keep a label on one line: fixed height of one text line, "..." when the text is too long. */
static void one_line(lv_obj_t *l)
{
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
}

/* A single-line label with its own width (percent or pixels). */
lv_obj_t *ui_label_line(lv_obj_t *parent, const lv_style_t *style, int32_t width)
{
    lv_obj_t *l = ui_label(parent, style, "");
    lv_obj_set_width(l, width);
    one_line(l);
    return l;
}

/* A single-line label that fills the remaining width of its row. */
lv_obj_t *ui_label_fill(lv_obj_t *parent, const lv_style_t *style, const char *text)
{
    lv_obj_t *l = ui_label(parent, style, text);
    one_line(l);
    lv_obj_set_flex_grow(l, 1);
    return l;
}

static size_t utf8_put(uint32_t cp, char *out)
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

void ui_icon_set(lv_obj_t *icon, uint32_t cp)
{
    char s[8] = { 0 };
    utf8_put(cp, s);
    lv_label_set_text(icon, s);
}

lv_obj_t *ui_icon(lv_obj_t *parent, const lv_style_t *style, bool weather, uint32_t cp)
{
    (void)weather;      /* the font is part of the style */
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_add_style(l, style, 0);
    ui_icon_set(l, cp);
    return l;
}

lv_obj_t *ui_divider(lv_obj_t *parent)
{
    lv_obj_t *d = ui_box(parent);
    lv_obj_set_size(d, lv_pct(100), 2);
    lv_obj_add_style(d, &g_st.divider, 0);
    return d;
}

void ui_show(lv_obj_t *o, bool on)
{
    if (on) {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

const char *ui_weekday_short(int wday)
{
    static const char *const d[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    return d[((wday % 7) + 7) % 7];
}

void ui_format_time(time_t t, char *out, size_t n)
{
    if (!t) {
        snprintf(out, n, "--");
        return;
    }
    struct tm tm, now;
    time_t cur = time(NULL);
    localtime_r(&t, &tm);
    localtime_r(&cur, &now);
    if (tm.tm_year == now.tm_year && tm.tm_yday == now.tm_yday) {
        snprintf(out, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
    } else if (cur - t < 6 * 24 * 3600 && cur > t) {
        snprintf(out, n, "%s %02d:%02d", ui_weekday_short(tm.tm_wday), tm.tm_hour, tm.tm_min);
    } else {
        static const char *const m[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
        snprintf(out, n, "%s %d", m[tm.tm_mon % 12], tm.tm_mday);
    }
}

/* Heading row of a card: icon, caption, optional trailing label. Returns the trailing label. */
lv_obj_t *ui_card_header(lv_obj_t *card, uint32_t icon_cp, const char *caption, lv_obj_t **caption_out)
{
    lv_obj_t *row = ui_row(card);
    lv_obj_set_style_pad_gap(row, 12, 0);
    if (icon_cp & UI_ICON_WX) {
        ui_icon(row, &g_st.icon_wx_s, true, icon_cp & ~UI_ICON_WX);
    } else if (icon_cp) {
        ui_icon(row, &g_st.icon_ui_s, false, icon_cp);
    }
    lv_obj_t *cap = ui_label_fill(row, &g_st.heading, caption);
    if (caption_out) {
        *caption_out = cap;
    }
    lv_obj_t *trail = ui_label(row, &g_st.small_muted, "");
    return trail;
}

/* ======================================================= Sheet helpers == */

/* A button of a fixed size with press feedback. Children are laid out in a centred row. */
lv_obj_t *ui_button(lv_obj_t *parent, int32_t w, int32_t h, const lv_style_t *style)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_style(b, style, 0);
    lv_obj_set_size(b, w, h);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    return b;
}

/* A label that stays on one line and ends in "..." when too long. */
lv_obj_t *ui_one_line(lv_obj_t *parent, const lv_style_t *style, const char *text)
{
    lv_obj_t *l = ui_label(parent, style, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
    return l;
}

lv_obj_t *ui_text_field(lv_obj_t *parent)
{
    lv_obj_t *ta = lv_textarea_create(parent);
    lv_textarea_set_one_line(ta, true);
    lv_obj_add_style(ta, &g_st.card, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(ta, 20, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(ta, 12, LV_PART_MAIN);
    lv_obj_add_style(ta, &g_st.text, 0);
    lv_obj_add_style(ta, &g_st.text_muted, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_style(ta, &g_st.colon, LV_PART_CURSOR);
    return ta;
}

void ui_keyboard_style(lv_obj_t *kb)
{
    lv_obj_set_style_bg_opa(kb, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(kb, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(kb, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(kb, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_column(kb, 8, LV_PART_MAIN);
    lv_obj_add_style(kb, &g_st.btn, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(kb, 0, LV_PART_ITEMS);
    lv_obj_add_style(kb, &g_st.text_strong, LV_PART_ITEMS);
}
