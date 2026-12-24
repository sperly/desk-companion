/* Network settings (wifi.*, time.*), shared by the firmware and the PC simulator. */

#include "net.h"

#include "sdkconfig.h"
#include "settings.h"

static net_cfg_t s_cfg;

/* NVS keys are the ones used before settings moved here, so stored values survive. */
static const setting_def_t s_defs[] = {
    { .key = "wifi.ssid", .label = "Wi-Fi network", .help = "Wi-Fi network name", .type = SETTING_STR,
      .max = NET_SSID_MAX - 1, .def_str = CONFIG_DESK_DEFAULT_WIFI_SSID, .nvs_key = "wifi_ssid",
      SETTING_FIELD(net_cfg_t, wifi_ssid) },
    { .key = "wifi.pass", .label = "Wi-Fi password", .help = "Wi-Fi password (empty = open network)",
      .type = SETTING_STR, .flags = SETTING_SECRET, .max = NET_PASS_MAX - 1,
      .def_str = CONFIG_DESK_DEFAULT_WIFI_PASS, .nvs_key = "wifi_pass", SETTING_FIELD(net_cfg_t, wifi_pass) },
    { .key = "time.tz", .label = "Timezone", .help = "POSIX timezone, e.g. CET-1CEST,M3.5.0,M10.5.0/3",
      .type = SETTING_STR, .min = 1, .max = NET_TZ_MAX - 1, .def_str = CONFIG_DESK_DEFAULT_TIMEZONE,
      .nvs_key = "tz", SETTING_FIELD(net_cfg_t, timezone) },
    { .key = "time.city", .label = "Timezone city",
      .help = "City picked in Settings > Time; time.tz holds its rule (one of net_zones)",
      .type = SETTING_STR, .flags = SETTING_HIDDEN, .max = NET_CITY_MAX - 1, .def_str = "Stockholm",
      .nvs_key = "tz_city", SETTING_FIELD(net_cfg_t, tz_city) },
    { .key = "time.ntp", .label = "NTP server", .help = "NTP server host name or address", .type = SETTING_STR,
      .min = 1, .max = NET_HOST_MAX - 1, .def_str = CONFIG_DESK_DEFAULT_NTP_SERVER, .nvs_key = "ntp",
      SETTING_FIELD(net_cfg_t, ntp_server) },
};

static const settings_group_t s_group = SETTINGS_GROUP("net", "Network and time", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

void net_settings(net_cfg_t *out)
{
    settings_read(&s_group, out);
}
