/* Serial console command "news": show the headlines or refetch. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_console.h"
#include "news.h"

static int cmd_news(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "refresh") == 0) {
        news_refresh();
        printf("refreshing... run 'news' again in a few seconds\n");
        return 0;
    }
    news_data_t *n = malloc(sizeof(*n));
    if (!n) {
        return 1;
    }
    int rc = 0;
    if (!news_get(n)) {
        printf("no news yet (network ready? 'status'; 'news refresh')\n");
        rc = 1;
    } else {
        const long age = (long)(time(NULL) - n->updated);
        printf("%u headlines (updated %ld min %ld s ago)\n", (unsigned)n->count, age / 60, age % 60);
        for (size_t i = 0; i < n->count; i++) {
            struct tm tm;
            char when[20] = "          ?";
            if (n->items[i].published) {
                gmtime_r(&n->items[i].published, &tm);
                strftime(when, sizeof(when), "%m-%d %H:%MZ", &tm);
            }
            printf("%2u %s [%s] %s\n", (unsigned)i + 1, when, n->items[i].source[0] ? n->items[i].source : "-",
                   n->items[i].title);
        }
    }
    free(n);
    return rc;
}

void news_console(void)
{
    const esp_console_cmd_t cmd = {
        .command = "news",
        .help = "Show news headlines, or force a refetch",
        .hint = "[refresh]",
        .func = cmd_news,
    };
    esp_console_cmd_register(&cmd);
}
