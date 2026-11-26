/*
 * The city list and a small evaluator for POSIX TZ rules ("CET-1CEST,M3.5.0,M10.5.0/3"),
 * so each city's time is computed without switching the process-wide TZ that the rest
 * of the firmware uses.
 */

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "worldclock.h"

/* Alphabetical. Rules as in the IANA database's POSIX footers (2025). */
const worldclock_city_t worldclock_cities[] = {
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
const int worldclock_city_count = sizeof(worldclock_cities) / sizeof(worldclock_cities[0]);

#define N_CITIES (sizeof(worldclock_cities) / sizeof(worldclock_cities[0]))
const char *worldclock_city_names[N_CITIES + 1];

/* The names for the ENUM settings, filled in before the settings group registers. */
void worldclock_names_fill(void)
{
    for (size_t i = 0; i < N_CITIES; i++) {
        worldclock_city_names[i] = worldclock_cities[i].name;
    }
}

/* =============================================================== TZ rules == */

typedef struct {
    int month, week, wday;      /* Mm.w.d: week 5 = last */
    int32_t time_s;             /* local time of the change, may be < 0 or > 24 h */
} tz_rule_t;

/* Days since 1970-01-01 of a civil date (proleptic Gregorian). */
int64_t worldclock_days(int y, int m, int d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = (int)(y - era * 400);
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static int days_in_month(int y, int m)
{
    static const int dm[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return m == 2 && leap ? 29 : dm[m - 1];
}

/* Seconds since the epoch of a rule's change in year y, as local time with `offset` (local - UTC). */
static int64_t rule_utc(const tz_rule_t *r, int y, int32_t offset)
{
    const int64_t first = worldclock_days(y, r->month, 1);
    const int first_wday = (int)((first % 7 + 7 + 4) % 7);      /* 1970-01-01 was a Thursday */
    int day = 1 + (r->wday - first_wday + 7) % 7 + (r->week - 1) * 7;
    while (day > days_in_month(y, r->month)) {
        day -= 7;
    }
    return (worldclock_days(y, r->month, day)) * 86400 + r->time_s - offset;
}

/* A zone name: letters, or anything in <...>. */
static const char *skip_name(const char *s)
{
    if (*s == '<') {
        const char *e = strchr(s, '>');
        return e ? e + 1 : NULL;
    }
    const char *b = s;
    while (isalpha((unsigned char)*s)) s++;
    return s - b >= 3 ? s : NULL;
}

/* [+-]hh[:mm[:ss]] in seconds. */
static const char *parse_hms(const char *s, int32_t *out)
{
    int sign = 1;
    if (*s == '+' || *s == '-') {
        sign = *s == '-' ? -1 : 1;
        s++;
    }
    if (!isdigit((unsigned char)*s)) {
        return NULL;
    }
    char *e;
    int32_t v = (int32_t)strtol(s, &e, 10) * 3600;
    s = e;
    for (int unit = 60; *s == ':' && unit >= 1; unit /= 60) {
        v += (int32_t)strtol(s + 1, &e, 10) * unit;
        s = e;
    }
    *out = sign * v;
    return s;
}

static const char *parse_rule(const char *s, tz_rule_t *r)
{
    if (*s != 'M') {
        return NULL;                    /* Jn and n forms: not used by the city list */
    }
    char *e;
    r->month = (int)strtol(s + 1, &e, 10);
    if (*e != '.') return NULL;
    r->week = (int)strtol(e + 1, &e, 10);
    if (*e != '.') return NULL;
    r->wday = (int)strtol(e + 1, &e, 10);
    s = e;
    r->time_s = 2 * 3600;
    if (*s == '/') {
        s = parse_hms(s + 1, &r->time_s);
    }
    if (!s || r->month < 1 || r->month > 12 || r->week < 1 || r->week > 5 || r->wday < 0 || r->wday > 6) {
        return NULL;
    }
    return s;
}

bool worldclock_tz_offset(const char *tz, time_t t, int32_t *offset_s, bool *dst)
{
    *dst = false;
    const char *s = skip_name(tz);
    int32_t std_west;
    if (!s || !(s = parse_hms(s, &std_west))) {
        return false;
    }
    const int32_t std = -std_west;      /* POSIX offsets count west of UTC */
    *offset_s = std;
    if (!*s) {
        return true;                    /* no daylight saving time */
    }
    if (!(s = skip_name(s))) {
        return false;
    }
    int32_t dst_off = std + 3600;
    if (*s && *s != ',') {
        int32_t w;
        if (!(s = parse_hms(s, &w))) {
            return false;
        }
        dst_off = -w;
    }
    tz_rule_t start, end;
    if (*s != ',' || !(s = parse_rule(s + 1, &start)) || *s != ',' || !(s = parse_rule(s + 1, &end))) {
        return false;
    }
    /* The rules are for the year as seen in standard time. */
    const int64_t days = ((int64_t)t + std) / 86400 - (((int64_t)t + std) % 86400 < 0);
    int y = 1970 + (int)(days / 365.2425);
    if (days < worldclock_days(y, 1, 1)) {
        y--;
    } else if (days >= worldclock_days(y + 1, 1, 1)) {
        y++;
    }
    const int64_t a = rule_utc(&start, y, std), b = rule_utc(&end, y, dst_off);
    /* Northern rules run start..end within the year; southern ones (and Dublin's winter
     * "daylight" time) wrap around New Year. */
    if (a < b ? (t >= a && t < b) : (t >= a || t < b)) {
        *dst = true;
        *offset_s = dst_off;
    }
    return true;
}
