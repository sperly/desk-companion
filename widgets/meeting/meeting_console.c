/* Serial console command "meeting": the link and lamp state, and a way to test without the PC. */

#include <stdio.h>
#include <string.h>

#include "esp_console.h"
#include "meeting.h"

static int cmd_meeting(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "set") == 0) {
        char line[MEETING_LINE_MAX];
        snprintf(line, sizeof(line), "SET %s", argv[2]);
        if (!meeting_inject(line)) {
            printf("unknown state; use one of:");
            for (int i = 0; i < MEETING_CALL_COUNT; i++) {
                printf(" %s", meeting_call_name((meeting_call_t)i));
            }
            printf(" OutputOn OutputMuted MicMuted MicUnmuted\n");
            return 1;
        }
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "button") == 0) {
        meeting_data_t d;
        meeting_get(&d);
        if (d.link != MEETING_LINK_CONNECTED) {
            printf("no PC connected\n");
            return 1;
        }
        meeting_toggle();
        printf("sent BTN MicToggle\n");
        return 0;
    }
    if (argc > 1) {
        printf("usage: meeting [set <state>|button]\n");
        return 1;
    }

    meeting_data_t d;
    meeting_get(&d);
    printf("link: %s%s%s\n", meeting_link_name(d.link), d.detail[0] ? " - " : "", d.detail);
    printf("state: %s%s\n", meeting_call_name(d.call), d.have_state ? "" : " (nothing received yet)");
    printf("speakers: %s, microphone: %s\n", d.output_muted ? "muted" : "on", d.mic_muted ? "muted" : "live");
    if (d.have_next) {
        printf("next: %s%s%s, in %ld min%s\n", d.next_start, d.next_start[0] ? " " : "", d.next_title,
               d.next_in_min, d.calendar_stale ? " (calendar out of date)" : "");
    } else {
        printf("next: none\n");
    }
    return 0;
}

void meeting_console(void)
{
    const esp_console_cmd_t cmd = {
        .command = "meeting",
        .help = "Show the meeting lamp link and state; set <state> shows a state as if the PC had sent it; "
                "button sends the mute button to the PC",
        .hint = "[set <state>|button]",
        .func = cmd_meeting,
    };
    esp_console_cmd_register(&cmd);
}
