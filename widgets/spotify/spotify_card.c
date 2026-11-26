/*
 * Spotify widget: cover art, the playing track with a moving progress bar, playback
 * buttons and the next tracks in the queue. Data types: spotify_ui.h.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "spotify.h"
#include "spotify_ui.h"
#include "ui_widget.h"

static lv_obj_t *s_sp_title, *s_sp_artist, *s_sp_album, *s_sp_pos, *s_sp_len, *s_sp_bar, *s_sp_play, *s_sp_idle;
static lv_obj_t *s_sp_main, *s_sp_art, *s_sp_art_icon;
static lv_image_dsc_t s_sp_art_dsc;
static bool s_sp_playing;
static uint32_t s_sp_base_s, s_sp_len_s, s_sp_base_ms;   /* last polled position, length, LVGL tick at that poll */
#define SP_ART_PX 280                                     /* the art box; Spotify's 300 px image is scaled to it */
#define SP_IDLE_TEXT "Nothing playing. Start Spotify on any device."
static struct {
    lv_obj_t *row, *title, *artist;
} s_q[WIDGET_SPOTIFY_QUEUE_MAX];
#define QUEUE_ROWS 4

static void sp_cmd_cb(lv_event_t *e)
{
    if (spotify_control((spotify_cmd_t)(intptr_t)lv_event_get_user_data(e)) != ESP_OK) {
        ESP_LOGW("spotify", "command ignored (not set up?)");
    }
}

static lv_obj_t *round_button(lv_obj_t *parent, bool primary, int size, uint32_t cp, lv_obj_t **icon_out,
                              spotify_cmd_t cmd)
{
    lv_obj_t *b = ui_box(parent);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, sp_cmd_cb, LV_EVENT_CLICKED, (void *)(intptr_t)cmd);
    lv_obj_set_size(b, size, size);
    lv_obj_add_style(b, primary ? &g_st.btn_primary : &g_st.btn, 0);
    lv_obj_t *ic = ui_icon(b, primary ? &g_st.btn_primary_icon : &g_st.btn_icon, false, cp);
    lv_obj_center(ic);
    if (icon_out) {
        *icon_out = ic;
    }
    return b;
}

static void spotify_show(const widget_spotify_t *s);

static lv_obj_t *spotify_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(card, 26, 0);

    s_sp_idle = ui_label(card, &g_st.text_muted, SP_IDLE_TEXT);
    lv_label_set_long_mode(s_sp_idle, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(s_sp_idle, lv_pct(100));
    ui_show(s_sp_idle, false);

    s_sp_main = ui_box(card);
    lv_obj_set_size(s_sp_main, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(s_sp_main, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_sp_main, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(s_sp_main, 26, 0);

    lv_obj_t *art = ui_box(s_sp_main);
    lv_obj_set_size(art, SP_ART_PX, SP_ART_PX);
    lv_obj_add_style(art, &g_st.art, 0);
    lv_obj_set_style_clip_corner(art, true, 0);
    s_sp_art_icon = ui_icon(art, &g_st.art_icon, false, IC_MUSIC);
    lv_obj_center(s_sp_art_icon);
    s_sp_art = lv_image_create(art);
    lv_obj_center(s_sp_art);
    ui_show(s_sp_art, false);

    lv_obj_t *info = ui_box(s_sp_main);
    lv_obj_set_size(info, 0, lv_pct(100));
    lv_obj_set_flex_grow(info, 1);
    lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(info, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *top = ui_col(info);
    lv_obj_set_width(top, lv_pct(100));
    lv_obj_set_style_pad_gap(top, 6, 0);
    lv_obj_t *hrow = ui_row(top);
    lv_obj_set_style_pad_gap(hrow, 10, 0);
    ui_icon(hrow, &g_st.icon_ui_s, false, IC_MUSIC);
    ui_label(hrow, &g_st.heading, "NOW PLAYING");
    s_sp_title = ui_label_line(top, &g_st.title_big, lv_pct(100));
    s_sp_artist = ui_label_line(top, &g_st.accent_text, lv_pct(100));
    s_sp_album = ui_label_line(top, &g_st.text_muted, lv_pct(100));

    lv_obj_t *prog = ui_row(info);
    lv_obj_set_style_pad_gap(prog, 14, 0);
    s_sp_pos = ui_label(prog, &g_st.small_muted, "0:00");
    s_sp_bar = lv_bar_create(prog);
    lv_obj_remove_style_all(s_sp_bar);
    lv_obj_set_height(s_sp_bar, 10);
    lv_obj_set_flex_grow(s_sp_bar, 1);
    lv_obj_add_style(s_sp_bar, &g_st.bar_bg, LV_PART_MAIN);
    lv_obj_add_style(s_sp_bar, &g_st.bar_ind, LV_PART_INDICATOR);
    lv_bar_set_range(s_sp_bar, 0, 1000);
    s_sp_len = ui_label(prog, &g_st.small_muted, "0:00");

    lv_obj_t *ctl = ui_row(info);
    lv_obj_set_flex_align(ctl, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(ctl, 26, 0);
    round_button(ctl, false, 78, IC_PREV, NULL, SPOTIFY_CMD_PREVIOUS);
    round_button(ctl, true, 100, IC_PAUSE, &s_sp_play, SPOTIFY_CMD_PLAY_PAUSE);
    round_button(ctl, false, 78, IC_NEXT, NULL, SPOTIFY_CMD_NEXT);

    lv_obj_t *q = ui_box(s_sp_main);
    lv_obj_set_size(q, 250, lv_pct(100));
    lv_obj_set_flex_flow(q, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(q, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_gap(q, 14, 0);
    lv_obj_t *qh = ui_row(q);
    lv_obj_set_style_pad_gap(qh, 10, 0);
    ui_icon(qh, &g_st.icon_ui_s, false, IC_QUEUE);
    ui_label(qh, &g_st.heading, "UP NEXT");
    for (int i = 0; i < QUEUE_ROWS; i++) {
        s_q[i].row = ui_col(q);
        lv_obj_set_width(s_q[i].row, lv_pct(100));
        lv_obj_set_style_pad_gap(s_q[i].row, 0, 0);
        s_q[i].title = ui_label_line(s_q[i].row, &g_st.text, lv_pct(100));
        s_q[i].artist = ui_label_line(s_q[i].row, &g_st.small_muted, lv_pct(100));
    }
    spotify_show(NULL);
    return card;
}

static void fmt_mmss(char *out, size_t n, uint32_t s)
{
    snprintf(out, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

/* Position label and bar for a given second. */
static void sp_show_progress(uint32_t pos_s, uint32_t len_s)
{
    char t[16];
    fmt_mmss(t, sizeof(t), pos_s);
    lv_label_set_text(s_sp_pos, t);
    fmt_mmss(t, sizeof(t), len_s);
    lv_label_set_text(s_sp_len, t);
    lv_bar_set_value(s_sp_bar, len_s ? (int32_t)((uint64_t)pos_s * 1000 / len_s) : 0, LV_ANIM_OFF);
}

static void spotify_show(const widget_spotify_t *s)
{
    if (!s_sp_main) {
        return;
    }
    const bool on = s && s->valid;
    ui_show(s_sp_idle, !on);
    ui_show(s_sp_main, on);
    if (!on) {
        lv_label_set_text(s_sp_idle, s && s->status[0] ? s->status : SP_IDLE_TEXT);
        s_sp_playing = false;
        return;
    }
    lv_label_set_text(s_sp_title, s->title);
    lv_label_set_text(s_sp_artist, s->artist);
    lv_label_set_text(s_sp_album, s->album);
    s_sp_playing = s->playing;
    s_sp_base_s = s->pos_s;
    s_sp_len_s = s->len_s;
    s_sp_base_ms = lv_tick_get();
    sp_show_progress(s_sp_base_s, s_sp_len_s);
    ui_icon_set(s_sp_play, s->playing ? IC_PAUSE : IC_PLAY);
    for (int i = 0; i < QUEUE_ROWS; i++) {
        const bool q = (size_t)i < s->queue_n;
        ui_show(s_q[i].row, q);
        if (q) {
            lv_label_set_text(s_q[i].title, s->queue[i].title);
            lv_label_set_text(s_q[i].artist, s->queue[i].artist);
        }
    }
}

/* Between polls the progress keeps moving while a track plays. */
static void spotify_tick(void)
{
    if (!s_sp_main || !s_sp_playing || !s_sp_len_s) {
        return;
    }
    uint32_t pos = s_sp_base_s + (lv_tick_get() - s_sp_base_ms) / 1000;
    if (pos > s_sp_len_s) {
        pos = s_sp_len_s;
    }
    sp_show_progress(pos, s_sp_len_s);
}

static void spotify_show_art(const widget_spotify_art_t *a)
{
    const uint16_t *px = a ? a->px : NULL;
    const uint16_t w = a ? a->w : 0, h = a ? a->h : 0;
    if (!s_sp_art) {
        return;
    }
    if (!px || !w || !h) {
        ui_show(s_sp_art, false);
        ui_show(s_sp_art_icon, true);
        return;
    }
    s_sp_art_dsc = (lv_image_dsc_t){
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_RGB565,
            .w = w,
            .h = h,
            .stride = (uint32_t)w * 2,
        },
        .data_size = (uint32_t)w * h * 2,
        .data = (const uint8_t *)px,
    };
    lv_image_set_src(s_sp_art, &s_sp_art_dsc);
    lv_image_set_scale(s_sp_art, (uint32_t)(SP_ART_PX * 256 / w));
    ui_show(s_sp_art, true);
    ui_show(s_sp_art_icon, false);
}

static void spotify_update(const char *topic, const void *data)
{
    if (strcmp(topic, "spotify") == 0) {
        spotify_show(data);
    } else if (strcmp(topic, "spotify.art") == 0) {
        spotify_show_art(data);
    }
}

/* ---- Service -> card. Runs in the Spotify task (and once when the card is created). ---- */

/* Cover art pixels for the card. Written and read only under the LVGL lock. */
static uint16_t *s_art_px;
static uint32_t s_art_id;                   /* id of the pixels in s_art_px; 0 = none shown */

static void to_ui(const spotify_data_t *d, widget_spotify_t *u)
{
    memset(u, 0, sizeof(*u));
    u->valid = d->has_track;
    u->playing = d->playing;
    snprintf(u->status, sizeof(u->status), "%s", d->status);
    snprintf(u->title, sizeof(u->title), "%s", d->now.title);
    snprintf(u->artist, sizeof(u->artist), "%s", d->now.artists);
    snprintf(u->album, sizeof(u->album), "%s", d->now.album);
    u->pos_s = d->position_s;
    u->len_s = d->length_s;
    u->queue_n = d->queue_n;
    for (size_t i = 0; i < d->queue_n && i < WIDGET_SPOTIFY_QUEUE_MAX; i++) {
        snprintf(u->queue[i].title, sizeof(u->queue[i].title), "%s", d->queue[i].title);
        snprintf(u->queue[i].artist, sizeof(u->queue[i].artist), "%s", d->queue[i].artists);
    }
}

/* With the LVGL lock held. */
static void show_current(const spotify_data_t *d, widget_spotify_t *u)
{
    to_ui(d, u);
    spotify_show(u);
    if (!s_art_px) {
        s_art_px = heap_caps_malloc(SPOTIFY_ART_MAX_PX * SPOTIFY_ART_MAX_PX * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (s_art_px) {
        uint16_t w = 0, h = 0;
        const uint32_t id = spotify_copy_art(s_art_id, s_art_px, &w, &h);
        if (id == 0) {
            spotify_show_art(NULL);
            s_art_id = 0;
        } else if (id != s_art_id && w && h) {
            const widget_spotify_art_t art = { s_art_px, w, h };
            spotify_show_art(&art);
            s_art_id = id;
        }
    }
}

void spotify_card_push(void)
{
    spotify_data_t *d = malloc(sizeof(*d));
    widget_spotify_t *u = malloc(sizeof(*u));
    if (d && u) {
        spotify_get(d);
        if (ui_lock()) {
            show_current(d, u);
            ui_unlock();
        }
    }
    free(d);
    free(u);
}

static lv_obj_t *spotify_create_current(lv_obj_t *parent)
{
    lv_obj_t *card = spotify_create(parent);
    spotify_data_t *d = malloc(sizeof(*d));
    widget_spotify_t *u = malloc(sizeof(*u));
    if (d && u) {
        spotify_get(d);
        show_current(d, u);             /* the service may have polled before the UI existed */
    }
    free(d);
    free(u);
    return card;
}

static const ui_widget_t s_widget = {
    .name = "spotify",
    .title = "Spotify",
    .description = "Now playing, playback buttons and the queue",
    .order = 40,
    .weight = 54,
    .min_w = 900,
    .create = spotify_create_current,
    .update = spotify_update,
    .tick = spotify_tick,
    .start = spotify_start,
    .console = spotify_console,
    .settings = &spotify_settings_page,
};
UI_WIDGET_REGISTER(s_widget)
