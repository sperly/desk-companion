/*
 * News widget card: the latest headlines from the RSS/Atom feeds, with source and time.
 *
 * Topic "news": const news_data_t *, NULL = nothing fetched yet.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "news.h"
#include "ui_widget.h"

#define NEWS_ROWS 5
static lv_obj_t *s_news_updated, *s_news_msg;
static struct {
    lv_obj_t *row, *title, *meta;
} s_n[NEWS_ROWS];

static void news_show(const news_data_t *n);

static lv_obj_t *news_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 0, 0);

    s_news_updated = ui_card_header(card, IC_NEWS, "NEWS", NULL);
    s_news_msg = ui_label(card, &g_st.text_muted, "Waiting for news...");
    ui_show(s_news_msg, false);

    lv_obj_t *list = ui_box(card);
    lv_obj_set_size(list, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    for (int i = 0; i < NEWS_ROWS; i++) {
        s_n[i].row = ui_col(list);
        lv_obj_set_size(s_n[i].row, lv_pct(100), 60);
        lv_obj_set_flex_align(s_n[i].row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_gap(s_n[i].row, 0, 0);
        s_n[i].title = ui_label_line(s_n[i].row, &g_st.text, lv_pct(100));
        s_n[i].meta = ui_label_line(s_n[i].row, &g_st.small_muted, lv_pct(100));
    }
    /* The service may have fetched before the UI existed. */
    news_data_t *n = malloc(sizeof(*n));
    news_show(n && news_get(n) ? n : NULL);
    free(n);
    return card;
}

static void news_show(const news_data_t *n)
{
    if (!s_news_updated) {
        return;
    }
    const bool have = n && n->count > 0;
    ui_show(s_news_msg, !have);
    char b[24];
    if (n) {
        ui_format_time(n->updated, b, sizeof(b));
        lv_label_set_text(s_news_updated, b);
    }
    for (int i = 0; i < NEWS_ROWS; i++) {
        const bool on = have && (size_t)i < n->count;
        ui_show(s_n[i].row, on);
        if (!on) {
            continue;
        }
        char meta[NEWS_SOURCE_MAX + 40];
        ui_format_time(n->items[i].published, b, sizeof(b));
        if (n->items[i].source[0]) {
            snprintf(meta, sizeof(meta), "%s  \xC2\xB7  %s", n->items[i].source, b);
        } else {
            snprintf(meta, sizeof(meta), "%s", b);
        }
        lv_label_set_text(s_n[i].title, n->items[i].title);
        lv_label_set_text(s_n[i].meta, meta);
    }
}

/* Topic "news": const news_data_t *, NULL = nothing fetched yet. */
static void news_update(const char *topic, const void *data)
{
    if (strcmp(topic, "news") == 0) {
        news_show(data);
    }
}

void news_card_push(void)
{
    news_data_t *n = malloc(sizeof(*n));        /* large: PSRAM on the device */
    if (!n) {
        return;
    }
    const bool have = news_get(n);
    if (ui_lock()) {
        ui_publish("news", have ? n : NULL);
        ui_unlock();
    }
    free(n);
}

static const ui_widget_t s_widget = {
    .name = "news",
    .title = "News",
    .description = "Latest headlines from your feeds",
    .order = 50,
    .weight = 46,
    .min_w = 520,
    .create = news_create,
    .update = news_update,
    .start = news_start,
    .console = news_console,
};
UI_WIDGET_REGISTER(s_widget)
