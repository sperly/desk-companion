/* Serial console command "mail": the unread list, a check now, and the new-mail sound. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio.h"
#include "esp_console.h"
#include "mail.h"
#include "settings.h"

static int sound_cmd(int argc, char **argv)
{
    if (argc == 2) {
        mail_cfg_t cfg;
        mail_settings(&cfg);
        for (int i = 0; i < SOUND_COUNT; i++) {
            printf("%c %d  %s\n", i == cfg.sound_id ? '*' : ' ', i, audio_sound_name((sound_id_t)i));
        }
        printf("sound %s, volume %u %%  (* = current; 'mail sound <id|name>' picks one, plays it)\n",
               cfg.sound ? "on" : "off", cfg.volume);
        return 0;
    }
    if (settings_set_value("mail.sound_name", argv[2]) != ESP_OK) {
        printf("unknown sound, run 'mail sound' for the list\n");
        return 1;
    }
    return 0;                           /* the change plays the sound (mail.c, on_setting) */
}

static int cmd_mail(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "refresh") == 0) {
        mail_refresh();
        printf("checking... run 'mail' again in a few seconds\n");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "sound") == 0 && argc <= 3) {
        return sound_cmd(argc, argv);
    }
    if (argc == 2 && strcmp(argv[1], "notify") == 0) {
        const esp_err_t err = mail_notify();
        printf("%s\n", err == ESP_OK ? "ok" : esp_err_to_name(err));
        return err == ESP_OK ? 0 : 1;
    }
    if (argc > 1) {
        printf("usage: mail [refresh|sound [id|name]|notify]\n");
        return 1;
    }
    mail_data_t *m = malloc(sizeof(*m));
    if (!m) {
        return 1;
    }
    const bool have = mail_get(m);
    printf("state: %s\n", mail_state_name(m->state));
    if (m->state == MAIL_STATE_NOT_CONFIGURED) {
        printf("set mail.user <address> and mail.pass <app password> (see 'list')\n");
    } else if (m->state == MAIL_STATE_AUTH_FAILED) {
        printf("Gmail rejected the login: use a Google app password (2-step verification required)\n");
    }
    if (have) {
        const long age = (long)(time(NULL) - m->updated);
        printf("%u unread, showing %u (updated %ld min %ld s ago)\n", m->unread, (unsigned)m->count, age / 60,
               age % 60);
        for (size_t i = 0; i < m->count; i++) {
            struct tm tm;
            char when[20] = "          ?";
            if (m->items[i].date) {
                gmtime_r(&m->items[i].date, &tm);
                strftime(when, sizeof(when), "%m-%d %H:%MZ", &tm);
            }
            printf("%2u %s  %-24s %s\n", (unsigned)i + 1, when, m->items[i].from, m->items[i].subject);
        }
    }
    free(m);
    return 0;
}

void mail_console(void)
{
    const esp_console_cmd_t cmd = {
        .command = "mail",
        .help = "Show the Gmail unread list; refresh checks now; sound lists or picks the new-mail sound; "
                "notify plays it",
        .hint = "[refresh|sound [id|name]|notify]",
        .func = cmd_mail,
    };
    esp_console_cmd_register(&cmd);
}
