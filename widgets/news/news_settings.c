/* News settings (news.*). Set from the console or DESK.CFG; no touch sheet. */

#include "news.h"
#include "settings.h"

static news_cfg_t s_cfg;

/* NVS keys are the ones used before settings moved here, so stored values survive. */
static const setting_def_t s_defs[] = {
    { .key = "news.feeds", .label = "Feeds", .help = "RSS/Atom feed URLs separated by spaces (empty = no news)",
      .type = SETTING_STR, .max = NEWS_FEEDS_MAX - 1,
      .def_str = "https://news.google.com/rss?hl=sv&gl=SE&ceid=SE:sv", .nvs_key = "news_feeds",
      SETTING_FIELD(news_cfg_t, feeds) },
    { .key = "news.count", .label = "Headlines", .help = "Headlines per feed", .type = SETTING_INT, .min = 1,
      .max = 20, .def_int = 10, .nvs_key = "news_count", SETTING_FIELD(news_cfg_t, count) },
    { .key = "news.refresh_min", .label = "Update every", .unit = " min",
      .help = "News refresh interval in minutes", .type = SETTING_INT, .min = 1, .max = 240, .def_int = 15,
      .nvs_key = "news_refresh", SETTING_FIELD(news_cfg_t, refresh_min) },
};

static const settings_group_t s_group = SETTINGS_GROUP("news", "News", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

void news_settings(news_cfg_t *out)
{
    settings_read(&s_group, out);
}
