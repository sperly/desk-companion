/* Mail settings (mail.*) and the Settings card and sheet built from them. */

#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "mail.h"
#include "settings.h"
#include "sdkconfig.h"
#include "ui_widget.h"

static mail_cfg_t s_cfg;

/* NVS keys are the ones used before settings moved here, so stored values survive. */
static const setting_def_t s_defs[] = {
    { .key = "mail.user", .label = "Gmail address", .hint = "name@gmail.com",
      .help = "Gmail address (empty = mail widget off)", .type = SETTING_STR, .flags = SETTING_REQUIRED,
      .max = MAIL_USER_MAX - 1, .nvs_key = "mail_user", SETTING_FIELD(mail_cfg_t, user) },
    { .key = "mail.pass", .label = "App password", .hint = "16 letters from Google: Security > App passwords",
      .help = "Gmail app password (16 characters, spaces are ignored)", .type = SETTING_STR,
      .flags = SETTING_SECRET | SETTING_REQUIRED, .max = MAIL_PASS_MAX - 1, .nvs_key = "mail_pass",
      SETTING_FIELD(mail_cfg_t, pass) },
    { .key = "mail.count", .label = "Messages", .help = "Unread messages to list", .type = SETTING_INT, .min = 1,
      .max = 10, .def_int = 5, .nvs_key = "mail_count", SETTING_FIELD(mail_cfg_t, count) },
    { .key = "mail.refresh_min", .label = "Check every", .unit = " min", .help = "Mail check interval in minutes",
      .type = SETTING_INT, .min = 1, .max = 59, .def_int = 5, .nvs_key = "mail_refresh",
      SETTING_FIELD(mail_cfg_t, refresh_min) },
    { .key = "mail.sound", .label = "Sound", .flags = SETTING_HIDDEN, .help = "Play a sound for new mail",
      .type = SETTING_BOOL, .max = 1, .def_int = 1, .nvs_key = "snd_en", SETTING_FIELD(mail_cfg_t, sound) },
    { .key = "mail.sound_name", .label = "Sound", .flags = SETTING_HIDDEN, .help = "New-mail sound",
      .type = SETTING_ENUM, .max = SOUND_COUNT - 1, .enum_names = audio_sound_names, .def_int = SOUND_CHIME,
      .nvs_key = "snd_id", SETTING_FIELD(mail_cfg_t, sound_id) },
    { .key = "mail.sound_volume", .label = "Volume", .unit = " %", .flags = SETTING_HIDDEN,
      .help = "New-mail sound volume in percent", .type = SETTING_INT, .max = 100, .step = 10,
      .def_int = CONFIG_DESK_DEFAULT_MAIL_SOUND_VOLUME, .nvs_key = "snd_vol", SETTING_FIELD(mail_cfg_t, volume) },
};

static const settings_group_t s_group = SETTINGS_GROUP("mail", "Mail", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

void mail_settings(mail_cfg_t *out)
{
    settings_read(&s_group, out);
}

/* ------------------------------------------------------------ Settings page --- */

static bool summary(char *value, size_t n)
{
    mail_cfg_t cfg;
    mail_settings(&cfg);
    snprintf(value, n, "%s", cfg.user[0] ? cfg.user : "Not set up");
    return cfg.user[0] != '\0';
}

static const char *check(const char *key, const char *value)
{
    if (strcmp(key, "mail.user") == 0 && !strchr(value, '@')) {
        return "Type the full Gmail address, like name@gmail.com.";
    }
    if (strcmp(key, "mail.pass") == 0) {
        int letters = 0;
        for (const char *c = value; *c; c++) {
            letters += *c != ' ';
        }
        if (letters != 16) {
            return "The app password has 16 letters (spaces are fine).";
        }
    }
    return NULL;
}

static const char *saved(void)
{
    return "Saved. Checking mail...";
}

static const char *const s_clear[] = { "mail.user", "mail.pass", NULL };

const ui_settings_page_t mail_settings_page = {
    .group = "mail",
    .title = "MAIL",
    .summary = summary,
    .status = mail_status_text,
    .check = check,
    .saved = saved,
    .sd_import = true,
    .clear_label = "Remove account",
    .clear_keys = s_clear,
    .cleared = "Mail account removed. The mail widget is off.",
};
