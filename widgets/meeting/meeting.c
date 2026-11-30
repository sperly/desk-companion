/*
 * Meeting widget: the lamp protocol and the state it drives.
 *
 * The BLE link (or the simulator's stand-in) calls meeting_link_rx() with each line the
 * PC sends and meeting_link_set() when the connection changes; those may come from the
 * Bluetooth host task and must stay short. They only queue the line and wake the worker
 * task, which parses it, answers, and hands the state to the card. The card's button
 * reaches the worker the same way, so nothing here blocks the LVGL task or the Bluetooth
 * task.
 */

#include "meeting.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "settings.h"

static const char *TAG = "meeting";

#define PROTOCOL_VERSION 1
#define QUEUE_LEN        8

typedef enum { EV_LINE, EV_LOCAL_LINE, EV_TOGGLE } event_kind_t;

typedef struct {
    event_kind_t kind;
    char         line[MEETING_RX_MAX];
} event_t;

static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static meeting_data_t s_data;
static event_t s_queue[QUEUE_LEN];
static unsigned s_head, s_count;

static const char *const s_call_names[MEETING_CALL_COUNT] = {
    "CallOff", "NotificationPending", "CallPending", "CallUnjoined", "Unknown", "CallOn", "CallMuted",
};

const char *meeting_call_name(meeting_call_t call)
{
    return call < MEETING_CALL_COUNT ? s_call_names[call] : "?";
}

const char *meeting_link_name(meeting_link_t link)
{
    switch (link) {
    case MEETING_LINK_DISABLED:    return "off";
    case MEETING_LINK_STARTING:    return "starting";
    case MEETING_LINK_ADVERTISING: return "waiting for the PC";
    case MEETING_LINK_CONNECTED:   return "connected";
    default:                       return "unavailable";
    }
}

bool meeting_call_blinks(meeting_call_t call)
{
    return call == MEETING_CALL_UNJOINED || call == MEETING_CALL_UNKNOWN || call == MEETING_CALL_MUTED;
}

/* The lamp at power-up, and after the PC goes away. */
static void clear_next(meeting_data_t *d)
{
    d->have_next = false;
    d->calendar_stale = false;
    d->next_in_min = 0;
    d->next_start[0] = '\0';
    d->next_title[0] = '\0';
}

static void reset_state(void)
{
    s_data.call = MEETING_CALL_UNKNOWN;
    s_data.output_muted = false;
    s_data.mic_muted = false;
    s_data.have_state = false;
    clear_next(&s_data);
}

static void ensure_lock(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        reset_state();
    }
}

static void wake(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

static void enqueue(event_kind_t kind, const char *line)
{
    ensure_lock();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_count < QUEUE_LEN) {
        event_t *ev = &s_queue[(s_head + s_count++) % QUEUE_LEN];
        ev->kind = kind;
        snprintf(ev->line, sizeof(ev->line), "%s", line ? line : "");
    } else {
        ESP_LOGW(TAG, "queue full, dropped a message");
    }
    xSemaphoreGive(s_lock);
    wake();
}

static bool dequeue(event_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool have = s_count > 0;
    if (have) {
        *out = s_queue[s_head];
        s_head = (s_head + 1) % QUEUE_LEN;
        s_count--;
    }
    xSemaphoreGive(s_lock);
    return have;
}

/* ================================================================ Protocol == */

/*
 * One command of the protocol, parsed as the lamp's firmware does: exactly "SET <word>" or
 * "HELLO <version>", words separated by blanks, anything else is ignored.
 */
typedef enum { CMD_NONE, CMD_HELLO, CMD_CALL, CMD_OUTPUT, CMD_MIC } cmd_kind_t;

typedef struct {
    cmd_kind_t     kind;
    int            hello_version;
    meeting_call_t call;
    bool           flag;                /* CMD_OUTPUT: muted; CMD_MIC: muted */
} cmd_t;

static bool parse(const char *line, cmd_t *out)
{
    char buf[MEETING_LINE_MAX];
    snprintf(buf, sizeof(buf), "%s", line);
    char *save = NULL;
    const char *head = strtok_r(buf, " \t", &save);
    const char *arg = head ? strtok_r(NULL, " \t", &save) : NULL;
    if (!head || !arg || strtok_r(NULL, " \t", &save)) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (strcmp(head, "HELLO") == 0) {
        char *end;
        const long v = strtol(arg, &end, 10);
        if (*end || v < 0 || v > 255) {
            return false;
        }
        out->kind = CMD_HELLO;
        out->hello_version = (int)v;
        return true;
    }
    if (strcmp(head, "SET") != 0) {
        return false;
    }
    for (int i = 0; i < MEETING_CALL_COUNT; i++) {
        if (strcmp(arg, s_call_names[i]) == 0) {
            out->kind = CMD_CALL;
            out->call = (meeting_call_t)i;
            return true;
        }
    }
    if (strcmp(arg, "OutputOn") == 0 || strcmp(arg, "OutputMuted") == 0) {
        out->kind = CMD_OUTPUT;
        out->flag = arg[6] == 'M';
        return true;
    }
    if (strcmp(arg, "MicMuted") == 0 || strcmp(arg, "MicUnmuted") == 0) {
        out->kind = CMD_MIC;
        out->flag = arg[3] == 'M';
        return true;
    }
    return false;
}

static void apply(const cmd_t *cmd)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    switch (cmd->kind) {
    case CMD_CALL:
        s_data.call = cmd->call;
        s_data.have_state = true;
        break;
    case CMD_OUTPUT:
        s_data.output_muted = cmd->flag;
        s_data.have_state = true;
        break;
    case CMD_MIC:
        s_data.mic_muted = cmd->flag;
        s_data.have_state = true;
        break;
    default:
        break;
    }
    xSemaphoreGive(s_lock);
}

/* Copy src, stopping before a character that would not fit whole. */
static void copy_text(char *dst, size_t n, const char *src)
{
    size_t used = 0;
    while (src[0] && used + 1 < n) {
        size_t k = 1;
        while ((src[k] & 0xC0) == 0x80) {
            k++;
        }
        if (used + k >= n) {
            break;
        }
        memcpy(dst + used, src, k);
        used += k;
        src += k;
    }
    dst[used] = '\0';
}

/* NEXT <json>, the service's next-meeting snapshot. A bad line is ignored. */
static void apply_next(const char *json)
{
    cJSON *root = cJSON_Parse(json);
    if (!root) {
        ESP_LOGW(TAG, "ignored NEXT: not JSON");
        return;
    }
    const cJSON *meeting = cJSON_GetObjectItemCaseSensitive(root, "meeting");
    const cJSON *stale = cJSON_GetObjectItemCaseSensitive(root, "calendar_stale");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    clear_next(&s_data);
    s_data.calendar_stale = cJSON_IsTrue(stale);
    if (cJSON_IsObject(meeting)) {
        const cJSON *title = cJSON_GetObjectItemCaseSensitive(meeting, "title");
        const cJSON *start = cJSON_GetObjectItemCaseSensitive(meeting, "start_local");
        const cJSON *mins = cJSON_GetObjectItemCaseSensitive(meeting, "starts_in_minutes");
        if (cJSON_IsString(title)) {
            copy_text(s_data.next_title, sizeof(s_data.next_title), title->valuestring);
        }
        if (cJSON_IsString(start)) {
            copy_text(s_data.next_start, sizeof(s_data.next_start), start->valuestring);
        }
        if (cJSON_IsNumber(mins)) {
            s_data.next_in_min = (long)mins->valuedouble;
        }
        s_data.have_next = s_data.next_title[0] != '\0';
    }
    xSemaphoreGive(s_lock);
    cJSON_Delete(root);
}

static void handle(const event_t *ev)
{
    if (ev->kind == EV_TOGGLE) {
        meeting_link_send("BTN MicToggle");
        return;
    }
    if (strncmp(ev->line, "NEXT", 4) == 0 && (ev->line[4] == '\0' || ev->line[4] == ' ')) {
        apply_next(ev->line[4] == ' ' ? ev->line + 5 : "");
        return;
    }
    cmd_t cmd;
    if (!parse(ev->line, &cmd)) {
        ESP_LOGD(TAG, "ignored: %s", ev->line);
        return;
    }
    if (cmd.kind == CMD_HELLO) {
        /* The lamp answers only the version it speaks, and the PC then gives up on it. */
        if (cmd.hello_version == PROTOCOL_VERSION && ev->kind == EV_LINE) {
            char ready[16];
            snprintf(ready, sizeof(ready), "READY %d", PROTOCOL_VERSION);
            meeting_link_send(ready);
        }
        return;
    }
    apply(&cmd);
}

static void worker(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        event_t ev;
        while (dequeue(&ev)) {
            handle(&ev);
        }
        meeting_card_push();
    }
}

/* ===================================================================== API == */

void meeting_get(meeting_data_t *out)
{
    ensure_lock();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_data;
    xSemaphoreGive(s_lock);
}

void meeting_toggle(void)
{
    enqueue(EV_TOGGLE, NULL);
}

bool meeting_inject(const char *line)
{
    if (strncmp(line, "NEXT", 4) == 0 && (line[4] == '\0' || line[4] == ' ')) {
        enqueue(EV_LOCAL_LINE, line);
        return true;
    }
    cmd_t cmd;
    if (!parse(line, &cmd) || cmd.kind == CMD_HELLO) {
        return false;
    }
    enqueue(EV_LOCAL_LINE, line);
    return true;
}

void meeting_link_rx(const char *line)
{
    enqueue(EV_LINE, line);
}

void meeting_link_set(meeting_link_t link, const char *detail)
{
    ensure_lock();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool was_connected = s_data.link == MEETING_LINK_CONNECTED;
    const bool changed = s_data.link != link || strcmp(s_data.detail, detail ? detail : "") != 0;
    s_data.link = link;
    snprintf(s_data.detail, sizeof(s_data.detail), "%s", detail ? detail : "");
    if (was_connected != (link == MEETING_LINK_CONNECTED)) {
        reset_state();                  /* a new PC knows nothing of what the last one said */
    }
    xSemaphoreGive(s_lock);
    if (changed) {
        wake();
    }
}

void meeting_preview_set(const meeting_data_t *d)
{
    ensure_lock();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_data = *d;
    xSemaphoreGive(s_lock);
    meeting_card_push();
}

static void on_setting(const char *key, void *ctx)
{
    meeting_link_restart();
}

esp_err_t meeting_start(void)
{
    ensure_lock();
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    ESP_RETURN_ON_FALSE(xTaskCreate(worker, "meeting", 6144, NULL, 4, &s_task) == pdPASS, ESP_ERR_NO_MEM, TAG,
                        "task");
    ESP_RETURN_ON_ERROR(settings_add_listener("meeting.", on_setting, NULL), TAG, "listener");
    return meeting_link_start();
}
