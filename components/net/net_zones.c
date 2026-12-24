/*
 * Cities and their time zones, for the timezone picker (Settings > Time) and the world
 * clock. Keep the order: the world clock stores its cities by index.
 */

#include "net.h"

/* Alphabetical. Rules as in the IANA database's POSIX footers (2025). */
const net_zone_t net_zones[] = {
    { "Amsterdam",     "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Anchorage",     "AKST9AKDT,M3.2.0,M11.1.0" },
    { "Athens",        "EET-2EEST,M3.5.0/3,M10.5.0/4" },
    { "Auckland",      "NZST-12NZDT,M9.5.0,M4.1.0/3" },
    { "Bangkok",       "<+07>-7" },
    { "Beijing",       "CST-8" },
    { "Berlin",        "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Buenos Aires",  "<-03>3" },
    { "Cairo",         "EET-2EEST,M4.5.5/0,M10.5.4/24" },
    { "Chicago",       "CST6CDT,M3.2.0,M11.1.0" },
    { "Copenhagen",    "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Denver",        "MST7MDT,M3.2.0,M11.1.0" },
    { "Dubai",         "<+04>-4" },
    { "Dublin",        "IST-1GMT0,M10.5.0,M3.5.0/1" },
    { "Helsinki",      "EET-2EEST,M3.5.0/3,M10.5.0/4" },
    { "Hong Kong",     "HKT-8" },
    { "Honolulu",      "HST10" },
    { "Istanbul",      "<+03>-3" },
    { "Jakarta",       "WIB-7" },
    { "Jerusalem",     "IST-2IDT,M3.4.4/26,M10.5.0" },
    { "Johannesburg",  "SAST-2" },
    { "Kathmandu",     "<+0545>-5:45" },
    { "Kyiv",          "EET-2EEST,M3.5.0/3,M10.5.0/4" },
    { "Lagos",         "WAT-1" },
    { "Lisbon",        "WET0WEST,M3.5.0/1,M10.5.0" },
    { "London",        "GMT0BST,M3.5.0/1,M10.5.0" },
    { "Los Angeles",   "PST8PDT,M3.2.0,M11.1.0" },
    { "Madrid",        "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Manila",        "PST-8" },
    { "Mexico City",   "CST6" },
    { "Moscow",        "MSK-3" },
    { "Mumbai",        "IST-5:30" },
    { "Nairobi",       "EAT-3" },
    { "New York",      "EST5EDT,M3.2.0,M11.1.0" },
    { "Oslo",          "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Paris",         "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Reykjavik",     "GMT0" },
    { "Rome",          "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "San Francisco", "PST8PDT,M3.2.0,M11.1.0" },
    { "Santiago",      "<-04>4<-03>,M9.1.6/24,M4.1.6/24" },
    { "Sao Paulo",     "<-03>3" },
    { "Seoul",         "KST-9" },
    { "Singapore",     "<+08>-8" },
    { "Stockholm",     "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Sydney",        "AEST-10AEDT,M10.1.0,M4.1.0/3" },
    { "Tehran",        "<+0330>-3:30" },
    { "Tokyo",         "JST-9" },
    { "Toronto",       "EST5EDT,M3.2.0,M11.1.0" },
    { "UTC",           "UTC0" },
    { "Vancouver",     "PST8PDT,M3.2.0,M11.1.0" },
    { "Warsaw",        "CET-1CEST,M3.5.0,M10.5.0/3" },
};
_Static_assert(sizeof(net_zones) / sizeof(net_zones[0]) == NET_ZONE_N, "update NET_ZONE_N in net.h");
const int net_zone_count = NET_ZONE_N;
