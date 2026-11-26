#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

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
 * marked as read. When new unread mail arrives, audio_notify_mail() is called.
 */
esp_err_t mail_init(void);

/** Copy the latest state. Always fills *out; returns true if a check has succeeded at least once. */
bool mail_get(mail_data_t *out);

/** Check now. Also happens automatically when a mail.* setting changes. */
void mail_refresh(void);

const char *mail_state_name(mail_state_t s);

#ifdef __cplusplus
}
#endif
