/*
 * One-time settings import from a "key=value" file on the uSD card. See sd_config.h.
 */

#include "sd_config.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "esp_log.h"

#include "sdcard.h"
#include "settings.h"

static const char *TAG = "sd_config";

/* Longest setting (news.feeds) is 384 characters, plus the key and some slack. */
#define LINE_MAX_LEN 512

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) {
        s++;
    }
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) {
        *--end = '\0';
    }
    return s;
}

esp_err_t sd_config_import(int *applied, int *failed)
{
    int ok = 0, bad = 0;
    if (applied) {
        *applied = 0;
    }
    if (failed) {
        *failed = 0;
    }
    if (!sdcard_mounted()) {
        return ESP_ERR_INVALID_STATE;
    }
    FILE *f = fopen(SD_CONFIG_PATH, "r");
    if (!f) {
        return ESP_ERR_NOT_FOUND;
    }

    static char line[LINE_MAX_LEN];   /* static: keeps it off the caller's stack */
    int lineno = 0;
    while (fgets(line, sizeof(line), f)) {
        lineno++;
        const size_t len = strlen(line);
        if (len == sizeof(line) - 1 && line[len - 1] != '\n' && !feof(f)) {
            ESP_LOGW(TAG, "line %d: too long, skipped", lineno);
            bad++;
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {
            }
            continue;
        }
        char *s = trim(line);
        if (!*s || *s == '#') {
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) {
            ESP_LOGW(TAG, "line %d: no '=', skipped", lineno);
            bad++;
            continue;
        }
        *eq = '\0';
        const char *key = trim(s);
        const char *value = trim(eq + 1);
        if (!*value) {
            /* A template line left blank must not wipe a stored value (a Spotify sign-in, say). */
            ESP_LOGI(TAG, "line %d: %s is empty, kept as it is", lineno, key);
            continue;
        }
        const esp_err_t err = settings_set_value(key, value);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "set %s", key);   /* never log values: they can be secrets */
            ok++;
        } else if (err == ESP_ERR_NOT_FOUND) {
            /* Most likely a widget that is not built in: not an error in the file. */
            ESP_LOGW(TAG, "line %d: no setting %s in this firmware, skipped", lineno, key);
        } else {
            ESP_LOGW(TAG, "line %d: %s rejected (%s)", lineno, key, esp_err_to_name(err));
            bad++;
        }
    }
    fclose(f);

    if (bad == 0) {
        if (unlink(SD_CONFIG_PATH) != 0) {
            ESP_LOGW(TAG, "could not delete %s", SD_CONFIG_PATH);
        }
    } else {
        unlink(SD_CONFIG_ERR_PATH);
        if (rename(SD_CONFIG_PATH, SD_CONFIG_ERR_PATH) != 0) {
            ESP_LOGW(TAG, "could not rename %s", SD_CONFIG_PATH);
        }
    }
    ESP_LOGI(TAG, "imported %d setting(s), %d failed%s", ok, bad,
             bad ? "; file renamed to " SD_CONFIG_ERR_PATH : "; file deleted");
    if (applied) {
        *applied = ok;
    }
    if (failed) {
        *failed = bad;
    }
    return ESP_OK;
}
