/* Mock headlines for the simulator's screenshots (built only by tools/simulator). */

#include <string.h>
#include <time.h>

#include "news.h"
#include "ui_widget.h"

static void preview(const char *widget, ui_preview_step_t step)
{
    if (step != UI_PREVIEW_DATA) {
        return;
    }
    static news_data_t n;
    const time_t now = time(NULL);
    memset(&n, 0, sizeof(n));
    n.updated = now - 300;
    n.count = 6;
    const struct { const char *t, *s; int ago; } items[6] = {
        { "Bangkok: Flera kritiskt skadade efter oljeexplosion", "Göteborgs-Posten", 20 },
        { "Signalfel ger förseningar i tågtrafiken torsdag", "UNT", 95 },
        { "Norrköping visar vägen för de rödgröna – här styr S, V, C och MP", "Dagens Nyheter", 110 },
        { "DN Direkt – Allt fler dödas i Ukraina – systrar sörjer sin mamma", "Dagens Nyheter", 130 },
        { "Par rånades när de låg och sov – hotades av man med järnrör", "SVT Nyheter", 190 },
        { "EU-ledare bråkar i Bryssel: ”Det blir en batalj”", "Västerbottens-Kuriren", 230 },
    };
    for (int i = 0; i < 6; i++) {
        strcpy(n.items[i].title, items[i].t);
        strcpy(n.items[i].source, items[i].s);
        n.items[i].published = now - items[i].ago * 60;
    }
    ui_publish("news", &n);
}
UI_PREVIEW_REGISTER("news", preview)
