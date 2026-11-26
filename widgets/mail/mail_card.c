/*
 * Mail widget card: unread count and the latest unread Gmail messages.
 *
 * Topic "mail": const mail_data_t *, NULL = not checked yet.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mail.h"
#include "ui_widget.h"

static lv_obj_t *s_mail_badge, *s_mail_badge_lbl, *s_mail_msg;
static struct {
    lv_obj_t *row, *from, *subject, *when, *div;
} s_mail[MAIL_MAX_ITEMS];
#define MAIL_ROWS 5

static void mail_show(const mail_data_t *m);

static lv_obj_t *mail_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 4, 0);

    lv_obj_t *head = ui_row(card);
    lv_obj_set_style_pad_gap(head, 12, 0);
    ui_icon(head, &g_st.icon_ui_s, false, IC_MAIL);
    ui_label_fill(head, &g_st.heading, "INBOX");
    s_mail_badge = ui_box(head);
    lv_obj_set_size(s_mail_badge, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_add_style(s_mail_badge, &g_st.badge, 0);
    s_mail_badge_lbl = ui_label(s_mail_badge, &g_st.badge_text, "0");
    ui_show(s_mail_badge, false);

    s_mail_msg = ui_label(card, &g_st.text_muted, "");
    lv_obj_set_width(s_mail_msg, lv_pct(100));
    lv_label_set_long_mode(s_mail_msg, LV_LABEL_LONG_MODE_WRAP);
    ui_show(s_mail_msg, false);

    lv_obj_t *list = ui_box(card);
    lv_obj_set_size(list, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    for (int i = 0; i < MAIL_ROWS; i++) {
        s_mail[i].row = ui_row(list);
        lv_obj_set_height(s_mail[i].row, 60);
        lv_obj_set_style_pad_gap(s_mail[i].row, 14, 0);
        lv_obj_t *col = ui_col(s_mail[i].row);
        lv_obj_set_width(col, 0);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_style_pad_gap(col, 0, 0);
        s_mail[i].from = ui_label_line(col, &g_st.text_strong, lv_pct(100));
        s_mail[i].subject = ui_label_line(col, &g_st.text_muted, lv_pct(100));
        s_mail[i].when = ui_label(s_mail[i].row, &g_st.small_muted, "");
    }
    /* The service may have checked before the UI existed. */
    mail_data_t *m = malloc(sizeof(*m));
    if (m) {
        mail_get(m);
    }
    mail_show(m && m->state != MAIL_STATE_NONE ? m : NULL);
    free(m);
    return card;
}

static void mail_show(const mail_data_t *m)
{
    static const mail_data_t none;
    if (!s_mail_badge) {
        return;
    }
    if (!m) {
        m = &none;                      /* MAIL_STATE_NONE: "Checking mail..." */
    }
    const char *msg = NULL;
    switch (m->state) {
    case MAIL_STATE_NONE:           msg = "Checking mail..."; break;
    case MAIL_STATE_NOT_CONFIGURED: msg = "Mail is not set up. Open Settings > Mail and enter your Gmail address and app password."; break;
    case MAIL_STATE_AUTH_FAILED:    msg = "Gmail rejected the login. Check the address and use an app password."; break;
    default: break;
    }
    const bool have_list = m->state == MAIL_STATE_OK || (m->state == MAIL_STATE_ERROR && m->count > 0);
    lv_label_set_text(s_mail_msg, msg ? msg : (m->state == MAIL_STATE_ERROR ? "Cannot reach Gmail, retrying..." : ""));
    ui_show(s_mail_msg, msg != NULL || m->state == MAIL_STATE_ERROR);

    ui_show(s_mail_badge, have_list && m->unread > 0);
    char b[32];
    snprintf(b, sizeof(b), "%u", m->unread);
    lv_label_set_text(s_mail_badge_lbl, b);

    for (int i = 0; i < MAIL_ROWS; i++) {
        const bool on = have_list && (size_t)i < m->count;
        ui_show(s_mail[i].row, on);
        if (!on) {
            continue;
        }
        lv_label_set_text(s_mail[i].from, m->items[i].from);
        lv_label_set_text(s_mail[i].subject, m->items[i].subject);
        char t[24];
        ui_format_time(m->items[i].date, t, sizeof(t));
        lv_label_set_text(s_mail[i].when, t);
    }
    if (have_list && m->count == 0 && m->state == MAIL_STATE_OK) {
        lv_label_set_text(s_mail_msg, "No unread mail");
        ui_show(s_mail_msg, true);
    }
}

/* Topic "mail": const mail_data_t *, NULL = not checked yet. */
static void mail_update(const char *topic, const void *data)
{
    if (strcmp(topic, "mail") == 0) {
        mail_show(data);
    }
}

void mail_card_push(void)
{
    mail_data_t *m = malloc(sizeof(*m));        /* large: PSRAM on the device */
    if (!m) {
        return;
    }
    mail_get(m);
    if (ui_lock()) {
        ui_publish("mail", m);
        ui_unlock();
    }
    free(m);
}

static const ui_widget_t s_widget = {
    .name = "mail",
    .title = "Mail",
    .description = "Unread Gmail messages",
    .order = 30,
    .weight = 33,
    .min_w = 440,
    .create = mail_create,
    .update = mail_update,
    .start = mail_start,
    .console = mail_console,
    .settings = &mail_settings_page,
};
UI_WIDGET_REGISTER(s_widget)
