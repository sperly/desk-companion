/* Serial console command "location": show, search and pick the place. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_console.h"
#include "location.h"
#include "settings.h"

static location_place_t s_found[LOCATION_SEARCH_MAX];
static size_t s_found_n;

static int search_cmd(int argc, char **argv)
{
    /* "location search Göteborg" or "location search Ale kommun": join all words */
    char query[LOCATION_NAME_MAX] = "";
    for (int i = 2; i < argc; i++) {
        if (i > 2) strlcat(query, " ", sizeof(query));
        strlcat(query, argv[i], sizeof(query));
    }
    s_found_n = 0;
    const esp_err_t err = location_search(query, s_found, LOCATION_SEARCH_MAX, &s_found_n);
    if (err == ESP_ERR_INVALID_ARG) {
        printf("usage: location search <at least 2 letters>\n");
        return 1;
    }
    if (err != ESP_OK) {
        printf("search failed: %s (network ready? 'status')\n", esp_err_to_name(err));
        return 1;
    }
    if (s_found_n == 0) {
        char cc[4] = "";
        settings_get_value("location.country", cc, sizeof(cc), false);
        printf("no places match '%s'%s%s\n", query, cc[0] ? " in country " : "", cc);
        printf("(country filter: location.country; 'set location.country \"\"' searches worldwide)\n");
        return 0;
    }
    for (size_t i = 0; i < s_found_n; i++) {
        const location_place_t *p = &s_found[i];
        char label[LOCATION_NAME_MAX];
        location_place_label(p, label, sizeof(label));
        printf("%2u  %-40s %8.4f %8.4f", (unsigned)i + 1, label, p->lat, p->lon);
        if (p->population) printf("  pop %u", (unsigned)p->population);
        printf("\n");
    }
    printf("use 'location pick <number>'\n");
    return 0;
}

static int cmd_location(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "search") == 0) {
        return search_cmd(argc, argv);
    }
    if (argc >= 2 && strcmp(argv[1], "pick") == 0) {
        const int n = argc == 3 ? atoi(argv[2]) : 0;
        if (n < 1 || (size_t)n > s_found_n) {
            printf("usage: location pick <number from the last 'location search'>\n");
            return 1;
        }
        if (location_select(&s_found[n - 1]) != ESP_OK) {
            printf("failed\n");
            return 1;
        }
    } else if (argc != 1) {
        printf("usage: location [search <text>|pick <n>]\n");
        return 1;
    }
    location_t loc;
    if (location_get(&loc)) {
        printf("%s  (%.4f, %.4f)\n", loc.name, loc.lat, loc.lon);
    } else if (loc.name[0]) {
        printf("%s  (position not known yet: looked up when the network is ready)\n", loc.name);
    } else {
        printf("no location set: 'location search <text>', then 'location pick <n>'\n");
    }
    return 0;
}

void location_console(void)
{
    const esp_console_cmd_t cmd = {
        .command = "location",
        .help = "Show the place used by weather, sun and moon; search <text> | pick <n>",
        .hint = "[search <text>|pick <n>]",
        .func = cmd_location,
    };
    esp_console_cmd_register(&cmd);
}
