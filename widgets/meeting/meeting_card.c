/*
 * Meeting widget card: a ring of 12 LEDs that does what the meeting-indicator lamp does
 * (solid or flashing green, blue, yellow and red), the state in words, the microphone and
 * speaker mute, and the lamp's button.
 *
 * Topic "meeting": const meeting_data_t *, NULL = nothing yet.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "meeting.h"
#include "ui_widget.h"

#define LED_COUNT   12
#define RING_SIZE   272
#define BLINK_MS    500             /* the lamp's period */

static lv_obj_t *s_ring, *s_link, *s_title, *s_detail, *s_when, *s_mic, *s_out, *s_button, *s_button_label;
static lv_timer_t *s_timer;
static meeting_data_t s_shown;
static bool s_blink_on = true;

/* The lamp's colours: WS2812B green, blue, yellow and red. */
static uint32_t call_color(meeting_call_t call)
{
    switch (call) {
    case MEETING_CALL_OFF:          return 0x2ECC71;
    case MEETING_CALL_NOTIFICATION: return 0x3B82F6;
    case MEETING_CALL_PENDING:
    case MEETING_CALL_UNJOINED:
    case MEETING_CALL_UNKNOWN:      return 0xFFC400;
    default:                        return 0xFF3B30;    /* in a call, muted or not */
    }
}

static bool linked(const meeting_data_t *d)
{
    return d->link == MEETING_LINK_CONNECTED;
}

/* ================================================================== The ring == */

static void circle(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, lv_color_t fill, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = fill;
    d.bg_opa = opa;
    const lv_area_t a = { cx - r, cy - r, cx + r, cy + r };
    lv_draw_rect(layer, &d, &a);
}

static void ring_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    const int32_t cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    const int32_t R = LV_MIN(lv_area_get_width(&a), lv_area_get_height(&a)) / 2;
    const int32_t dot = R * 12 / 100;
    const int32_t glow = dot + R * 6 / 100;
    const int32_t ring = R - glow - 2;

    const ui_theme_t *t = ui_theme_current();
    /* An LED that is off: the surface it sits on, a little toward the text colour. A glassy
     * card is see-through, so the background is the surface there. */
    const lv_color_t surface = lv_color_hex(t->card_opa < 200 ? t->bg : t->card);
    const lv_color_t unlit = lv_color_mix(lv_color_hex(t->text), surface, t->dark ? 26 : 40);

    /* The lamp's housing. */
    lv_draw_rect_dsc_t rim;
    lv_draw_rect_dsc_init(&rim);
    rim.radius = LV_RADIUS_CIRCLE;
    rim.bg_opa = LV_OPA_TRANSP;
    rim.border_width = 2;
    rim.border_color = lv_color_mix(lv_color_hex(t->text), lv_color_hex(t->card), t->dark ? 22 : 28);
    rim.border_opa = LV_OPA_COVER;
    const lv_area_t housing = { cx - R, cy - R, cx + R, cy + R };
    lv_draw_rect(layer, &rim, &housing);

    const bool on = linked(&s_shown) && (!meeting_call_blinks(s_shown.call) || s_blink_on);
    const lv_color_t lit = lv_color_hex(call_color(s_shown.call));
    /* A flashing LED in its dark phase is dull, not black. */
    const lv_color_t fill = !linked(&s_shown) ? unlit : on ? lit : lv_color_mix(lit, unlit, 36);

    for (int i = 0; i < LED_COUNT; i++) {
        const float angle = (float)i * (2.0f * (float)M_PI / LED_COUNT);   /* 0 = top, clockwise */
        const int32_t x = cx + (int32_t)lroundf((float)ring * sinf(angle));
        const int32_t y = cy - (int32_t)lroundf((float)ring * cosf(angle));
        if (on) {
            circle(layer, x, y, glow, lit, 46);
        }
        circle(layer, x, y, dot, fill, LV_OPA_COVER);
    }
}

static void ring_delete_cb(lv_event_t *e)
{
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
    s_ring = NULL;
}

static void blink_cb(lv_timer_t *t)
{
    s_blink_on = !s_blink_on;
    if (s_ring && linked(&s_shown) && meeting_call_blinks(s_shown.call)) {
        lv_obj_invalidate(s_ring);
    }
}

/* ===================================================================== Texts == */

static void state_text(const meeting_data_t *d, const char **title, const char **detail, char *buf, size_t n)
{
    switch (d->link) {
    case MEETING_LINK_DISABLED:
        *title = "Bluetooth is off";
        *detail = "Switch it on in Settings > Meeting.";
        return;
    case MEETING_LINK_STARTING:
        *title = "Starting Bluetooth";
        *detail = "One moment...";
        return;
    case MEETING_LINK_ADVERTISING:
        *title = "Waiting for the PC";
        snprintf(buf, n, "Pair with \"%s\" from the meeting-indicator service.", d->detail);
        *detail = buf;
        return;
    case MEETING_LINK_UNAVAILABLE:
        *title = "Bluetooth unavailable";
        *detail = d->detail[0] ? d->detail : "The co-processor has no Bluetooth.";
        return;
    default:
        break;
    }
    switch (d->call) {
    case MEETING_CALL_OFF:
        *title = "Available";
        *detail = "No meeting right now.";
        break;
    case MEETING_CALL_NOTIFICATION:
        *title = "Notification";
        *detail = "Something needs your attention.";
        break;
    case MEETING_CALL_PENDING:
        *title = "Meeting soon";
        *detail = "A meeting is about to start.";
        break;
    case MEETING_CALL_UNJOINED:
        *title = "Meeting started";
        *detail = "You have not joined yet.";
        break;
    case MEETING_CALL_UNKNOWN:
        *title = d->have_state ? "Status unknown" : "Connected";
        *detail = d->have_state ? "The calendar or presence is out of date." : "Waiting for the first status.";
        break;
    case MEETING_CALL_ON:
        *title = "In a call";
        *detail = "Microphone is live.";
        break;
    default:
        *title = "In a call";
        *detail = "Microphone is muted.";
        break;
    }
}

/* "14:30 · in 45 min", empty when the service has not named a meeting. */
static void when_text(const meeting_data_t *d, char *buf, size_t n)
{
    buf[0] = '\0';
    if (!linked(d) || !d->have_next) {
        return;
    }
    const long m = d->next_in_min;
    char when[40];
    if (m <= 0) {
        snprintf(when, sizeof(when), "now");
    } else if (m == 1) {
        snprintf(when, sizeof(when), "in 1 min");
    } else if (m < 60) {
        snprintf(when, sizeof(when), "in %ld min", m);
    } else if (m % 60 == 0) {
        snprintf(when, sizeof(when), "in %ld h", m / 60);
    } else {
        snprintf(when, sizeof(when), "in %ld h %ld min", m / 60, m % 60);
    }
    if (d->next_start[0]) {
        snprintf(buf, n, "%s · %s", d->next_start, when);
    } else {
        snprintf(buf, n, "%s", when);
    }
    if (d->calendar_stale) {
        strncat(buf, " · out of date", n - strlen(buf) - 1);
    }
}

static bool in_meeting(meeting_call_t call)
{
    return call == MEETING_CALL_ON || call == MEETING_CALL_MUTED || call == MEETING_CALL_PENDING ||
           call == MEETING_CALL_UNJOINED;
}

static void show(const meeting_data_t *d)
{
    static const meeting_data_t none = { .call = MEETING_CALL_UNKNOWN };
    if (!s_ring) {
        return;
    }
    if (!d) {
        d = &none;
    }
    const bool restart_blink = d->link != s_shown.link || d->call != s_shown.call;
    s_shown = *d;
    if (restart_blink) {
        s_blink_on = true;                  /* a new state shows at once, then flashes */
        lv_timer_reset(s_timer);
    }

    char buf[96];
    const char *title, *detail;
    state_text(d, &title, &detail, buf, sizeof(buf));
    if (linked(d) && d->have_next && d->next_title[0]) {
        detail = d->next_title;             /* the subject, in place of the generic sentence */
    }
    lv_label_set_text(s_title, title);
    lv_label_set_text(s_detail, detail);
    char when[72];
    when_text(d, when, sizeof(when));
    lv_label_set_text(s_when, when);
    lv_obj_set_hidden(s_when, when[0] == '\0');
    lv_label_set_text(s_link, linked(d) ? "Connected" : "Not connected");

    const bool known = linked(d) && d->have_state;
    const bool mic_muted = d->mic_muted || d->call == MEETING_CALL_MUTED;
    lv_label_set_text(s_mic, !known ? "-" : mic_muted ? "Muted" : "Live");
    lv_label_set_text(s_out, !known ? "-" : d->output_muted ? "Muted" : "On");

    /* The lamp's button mutes the microphone in a meeting and the speakers otherwise. */
    const bool mic = in_meeting(d->call);
    const bool muted = mic ? mic_muted : d->output_muted;
    char label[40];
    snprintf(label, sizeof(label), "%s %s", muted ? "Unmute" : "Mute", mic ? "microphone" : "speakers");
    lv_label_set_text(s_button_label, label);
    lv_obj_set_style_opa(s_button, linked(d) ? LV_OPA_COVER : LV_OPA_40, 0);

    lv_obj_invalidate(s_ring);
}

static void button_cb(lv_event_t *e)
{
    (void)e;
    if (linked(&s_shown)) {
        meeting_toggle();
    }
}

/* ===================================================================== Card == */

static lv_obj_t *meeting_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 8, 0);
    s_link = ui_card_header(card, IC_SCHEDULE, "MEETING", NULL);

    lv_obj_t *row = ui_row(card);
    lv_obj_set_flex_grow(row, 1);
    lv_obj_set_style_pad_gap(row, 32, 0);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_ring = ui_box(row);
    lv_obj_set_size(s_ring, RING_SIZE, RING_SIZE);
    lv_obj_add_event_cb(s_ring, ring_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_ring, ring_delete_cb, LV_EVENT_DELETE, NULL);

    lv_obj_t *info = ui_col(row);
    lv_obj_set_width(info, 0);
    lv_obj_set_flex_grow(info, 1);
    lv_obj_set_style_pad_gap(info, 8, 0);
    s_title = ui_label_line(info, &g_st.title_big, lv_pct(100));
    s_detail = ui_label(info, &g_st.text_muted, "");
    lv_obj_set_width(s_detail, lv_pct(100));
    lv_label_set_long_mode(s_detail, LV_LABEL_LONG_MODE_WRAP);
    s_when = ui_label(info, &g_st.text_muted, "");
    lv_obj_set_width(s_when, lv_pct(100));
    lv_label_set_long_mode(s_when, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_hidden(s_when, true);

    lv_obj_t *gap = ui_box(info);
    lv_obj_set_size(gap, 1, 8);
    lv_obj_t *mic = ui_row(info);
    ui_label_fill(mic, &g_st.heading, "MICROPHONE");
    s_mic = ui_label(mic, &g_st.text_strong, "-");
    lv_obj_t *out = ui_row(info);
    ui_label_fill(out, &g_st.heading, "SPEAKERS");
    s_out = ui_label(out, &g_st.text_strong, "-");

    s_button = ui_button(info, lv_pct(100), 64, &g_st.btn);
    s_button_label = ui_label(s_button, &g_st.text_strong, "");
    lv_obj_add_event_cb(s_button, button_cb, LV_EVENT_CLICKED, NULL);

    s_timer = lv_timer_create(blink_cb, BLINK_MS, NULL);

    /* The link may have been up before the UI existed. */
    meeting_data_t d;
    meeting_get(&d);
    memset(&s_shown, 0, sizeof(s_shown));
    s_shown.link = (meeting_link_t)-1;      /* so that show() starts the blink phase */
    show(&d);
    return card;
}

static void meeting_update(const char *topic, const void *data)
{
    if (strcmp(topic, "meeting") == 0) {
        show(data);
    } else if (strcmp(topic, "theme") == 0 && s_ring) {
        lv_obj_invalidate(s_ring);          /* the ring takes its colours from the theme */
    }
}

void meeting_card_push(void)
{
    meeting_data_t d;
    meeting_get(&d);
    if (ui_lock()) {
        ui_publish("meeting", &d);
        ui_unlock();
    }
}

static const ui_widget_t s_widget = {
    .name = "meeting",
    .title = "Meeting",
    .description = "Teams meeting lamp: a ring of LEDs driven over Bluetooth",
    .order = 25,
    .weight = 36,
    .min_w = 760,
    .default_off = true,
    .create = meeting_create,
    .update = meeting_update,
    .start = meeting_start,
    .console = meeting_console,
    .settings = &meeting_settings_page,
};
UI_WIDGET_REGISTER(s_widget)
