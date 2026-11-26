/* Mock inbox for the simulator's screenshots (built only by tools/simulator). */

#include <string.h>
#include <time.h>

#include "mail.h"
#include "settings.h"
#include "ui_widget.h"

static void preview(const char *widget, ui_preview_step_t step)
{
    if (step != UI_PREVIEW_DATA) {
        return;
    }
    settings_set_value("mail.user", "anna.svensson@gmail.com");
    settings_set_value("mail.pass", "abcdabcdabcdabcd");

    static mail_data_t m;
    const time_t now = time(NULL);
    memset(&m, 0, sizeof(m));
    m.state = MAIL_STATE_OK;
    m.updated = now;
    m.unread = 12;
    m.count = 5;
    const struct { const char *from, *subject; int ago; } mails[5] = {
        { "Björn Åkesson", "Välkommen till oss – här är din faktura för november", 8 },
        { "Skatteverket", "Din deklaration är klar att granska", 95 },
        { "GitHub", "[DeskCompanion] Run failed: build (push)", 190 },
        { "Anna Svensson", "Re: Middag på lördag?", 60 * 27 },
        { "SJ", "Din biljett till Göteborg den 3 december", 60 * 60 * 3 },
    };
    for (int i = 0; i < 5; i++) {
        m.items[i].uid = 100 - i;
        strcpy(m.items[i].from, mails[i].from);
        strcpy(m.items[i].subject, mails[i].subject);
        m.items[i].date = now - mails[i].ago * 60;
    }
    mail_preview_set(&m);
}
UI_PREVIEW_REGISTER("mail", preview)
