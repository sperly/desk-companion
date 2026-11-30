/*
 * The meeting widget's link in the simulator: there is no Bluetooth on the PC side of the
 * simulator, so the card shows "unavailable". The firmware build does not list this file;
 * it uses device/meeting_ble.c.
 */

#include <stdio.h>

#include "meeting.h"

esp_err_t meeting_link_start(void)
{
    meeting_link_set(MEETING_LINK_UNAVAILABLE, "Not in the simulator.");
    return ESP_OK;
}

void meeting_link_restart(void)
{
}

void meeting_link_send(const char *line)
{
    printf("meeting: to the PC: %s\n", line);
}
