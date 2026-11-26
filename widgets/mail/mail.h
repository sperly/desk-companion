#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

/*
 * Mail widget, internal interface between its parts:
 *   mail.c          service: Gmail over IMAP with an app password, new-mail sound
 *   mail_card.c     the dashboard card and the widget descriptor
 *   mail_settings.c settings group (mail.*) and the Settings card and sheet
 *   mail_console.c  serial console command "mail"
 *   preview.c       mock inbox for the simulator's screenshots
 */

#ifdef __cplusplus
extern "C" {
#endif

#define MAIL_USER_MAX 64
#define MAIL_PASS_MAX 64

/** Settings (keys mail.*). */
typedef struct {
    char     user[MAIL_USER_MAX];       /* full address, empty = widget off */
    char     pass[MAIL_PASS_MAX];       /* Google app password */
    uint8_t  count;                     /* latest unread messages to list */
    uint16_t refresh_min;
    bool     sound;                     /* play a sound for new mail */
    uint8_t  sound_id;                  /* sound_id_t (audio.h) */
    uint8_t  volume;                    /* 0-100 % */
} mail_cfg_t;

void mail_settings(mail_cfg_t *out);

#define MAIL_MAX_ITEMS   10
#define MAIL_FROM_MAX    48
#define MAIL_SUBJECT_MAX 96

typedef enum {
    MAIL_STATE_NONE = 0,        /* nothing fetched yet */
    MAIL_STATE_OK,
    MAIL_STATE_NOT_CONFIGURED,  /* mail.user / mail.pass not set */
    MAIL_STATE_AUTH_FAILED,     /* Gmail rejected the address or app password */
    MAIL_STATE_ERROR,           /* network or protocol problem; items are from the last good fetch */
} mail_state_t;

typedef struct {
    uint32_t uid;
    char     from[MAIL_FROM_MAX];       /* display name, or the address if there is none */
    char     subject[MAIL_SUBJECT_MAX];
    time_t   date;                      /* 0 if unknown */
} mail_item_t;

typedef struct {
    mail_state_t state;
    time_t       updated;               /* last successful check */
    unsigned     unread;                /* total unread messages in the inbox */
    size_t       count;                 /* entries in items[] (latest unread first) */
    mail_item_t  items[MAIL_MAX_ITEMS];
} mail_data_t;

/**
 * Start the background task. Gmail is read over IMAP with an app password
 * (mail.user, mail.pass). The inbox is opened read-only, so nothing is
 * marked as read. When new unread mail arrives, mail_notify() plays the sound.
 */
esp_err_t mail_start(void);

/** Copy the latest state. Always fills *out; returns true if a check has succeeded at least once. */
bool mail_get(mail_data_t *out);

/** Check now. Also happens automatically when a mail.* setting changes. */
void mail_refresh(void);

const char *mail_state_name(mail_state_t s);

/** Play the new-mail sound if mail.sound is on. */
esp_err_t mail_notify(void);

/** One line on how the account is doing ("Connected, 3 unread"). */
void mail_status_text(char *out, size_t n);

/* Glue between the parts */
struct ui_settings_page;
extern const struct ui_settings_page mail_settings_page;
void mail_card_push(void);              /* hand the latest state to the card */
void mail_console(void);                /* register the console command */
void mail_preview_set(const mail_data_t *d);    /* simulator screenshots: show this without a server */

#ifdef __cplusplus
}
#endif
