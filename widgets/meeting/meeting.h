#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * Meeting widget: this display is the lamp of the meeting-indicator service that runs on
 * the PC (github.com/sperly/meeting-assistant). The service reads Teams presence and the
 * calendar and sends the call state over Bluetooth LE; the card shows it as a ring of 12
 * LEDs, in the same colours and blinking as the lamp, and a button on the card is the
 * lamp's mute button.
 *
 *   meeting.c           the protocol (one text line per message), the state, the worker task
 *   meeting_card.c      the dashboard card with the LED ring, and the widget descriptor
 *   meeting_settings.c  settings group (meeting.*) and the Settings card
 *   meeting_console.c   serial console command "meeting"
 *   device/meeting_ble.c   the BLE link: GATT server of the lamp, over the C6 (device only)
 *   meeting_ble_sim.c   stand-in link for the simulator (built by the simulator only)
 *   preview.c           mock state for the simulator's screenshots
 *
 * The protocol and the GATT service are the lamp's. One line is added for this display; the
 * lamp firmware ignores any line it does not know:
 *   host -> lamp   "HELLO 1"  answered with "READY 1"
 *                  "SET <CallOff|NotificationPending|CallPending|CallUnjoined|Unknown|CallOn|CallMuted>"
 *                  "SET <OutputOn|OutputMuted>"   speakers: the lamp's red LED
 *                  "SET <MicMuted|MicUnmuted>"    a hint, no LED on the lamp
 *                  "NEXT <json>"      the service's next-meeting snapshot, shortened
 *   lamp -> host   "BTN MicToggle"   the button was pressed
 *
 * NEXT is the same object as next-meeting.json without updated_at:
 *   {"meeting":{"title","start_local","starts_in_minutes"}|null,"calendar_stale":bool}
 */

#ifdef __cplusplus
extern "C" {
#endif

#define MEETING_NAME_MAX   30       /* BLE name; it has to fit the 31 byte scan response */
#define MEETING_LINE_MAX   80
#define MEETING_RX_MAX     512      /* a NEXT line: the JSON, with the title already shortened */
#define MEETING_DETAIL_MAX 48
#define MEETING_TITLE_MAX  80       /* the meeting subject shown on the card */

/** Settings (keys meeting.*). */
typedef struct {
    bool ble;                       /* advertise and accept the PC */
    char name[MEETING_NAME_MAX];    /* BLE name; ble.name in the service's config.toml */
} meeting_cfg_t;

void meeting_settings(meeting_cfg_t *out);

/* The lamp's states, in the order of its protocol. */
typedef enum {
    MEETING_CALL_OFF = 0,           /* solid green */
    MEETING_CALL_NOTIFICATION,      /* solid blue */
    MEETING_CALL_PENDING,           /* solid yellow: a meeting starts soon */
    MEETING_CALL_UNJOINED,          /* flashing yellow: it has started and you have not joined */
    MEETING_CALL_UNKNOWN,           /* flashing yellow: calendar or presence is stale */
    MEETING_CALL_ON,                /* solid red */
    MEETING_CALL_MUTED,             /* flashing red */
    MEETING_CALL_COUNT,
} meeting_call_t;

typedef enum {
    MEETING_LINK_DISABLED = 0,      /* meeting.ble is off */
    MEETING_LINK_STARTING,          /* bringing Bluetooth up on the C6 */
    MEETING_LINK_ADVERTISING,       /* waiting for the PC */
    MEETING_LINK_CONNECTED,         /* the PC is connected */
    MEETING_LINK_UNAVAILABLE,       /* no Bluetooth; `detail` says why */
} meeting_link_t;

typedef struct {
    meeting_link_t link;
    char           detail[MEETING_DETAIL_MAX];  /* why the link is unavailable; the name while advertising */
    meeting_call_t call;            /* UNKNOWN until the PC has said otherwise, like the lamp at power-up */
    bool           output_muted;    /* speakers (SET OutputMuted) */
    bool           mic_muted;       /* SET MicMuted */
    bool           have_state;      /* the PC has sent a SET since it connected */
    bool           have_next;       /* NEXT named a meeting; false when it said null, or none has arrived */
    bool           calendar_stale;  /* the service's calendar has not refreshed recently */
    long           next_in_min;     /* whole minutes until next_start, as of the last NEXT */
    char           next_start[8];   /* local start, "HH:MM" */
    char           next_title[MEETING_TITLE_MAX];
} meeting_data_t;

/** Start the worker task and the Bluetooth link. */
esp_err_t meeting_start(void);

/** Copy of the state. */
void meeting_get(meeting_data_t *out);

/** The lamp's button: tells the PC to toggle the mute (what it mutes depends on the call state). */
void meeting_toggle(void);

/**
 * Handle a protocol line as if the PC had sent it, without a reply. For the console and
 * the screenshots. false if it is not a command of the protocol.
 */
bool meeting_inject(const char *line);

const char *meeting_call_name(meeting_call_t call);     /* the protocol's word, "CallOn" */
const char *meeting_link_name(meeting_link_t link);

/** True for the states where the lamp blinks. */
bool meeting_call_blinks(meeting_call_t call);

/* ---- The link: BLE on the device (device/meeting_ble.c), a stand-in in the simulator. ---- */

/** Start the link. It reports through meeting_link_set() and delivers lines through meeting_link_rx(). */
esp_err_t meeting_link_start(void);
/** meeting.* changed: advertise under the new name, or stop. Safe from any task. */
void meeting_link_restart(void);
/** Send one line (no newline) to the PC. Does nothing when no PC is connected. Never blocks for long. */
void meeting_link_send(const char *line);

/* Called by the link, from any task. */
void meeting_link_set(meeting_link_t link, const char *detail);
void meeting_link_rx(const char *line);

/* Glue between the parts */
struct ui_settings_page;
extern const struct ui_settings_page meeting_settings_page;
void meeting_card_push(void);               /* hand the state to the card */
void meeting_console(void);                 /* register the console command */
void meeting_preview_set(const meeting_data_t *d);  /* simulator screenshots: show this without a link */

#ifdef __cplusplus
}
#endif
