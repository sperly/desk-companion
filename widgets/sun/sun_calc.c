/* Sun position from the NOAA "General Solar Position Calculations" approximations. */

#include <math.h>

#include "sun.h"

#define RAD (M_PI / 180.0)

int64_t sun_days(int y, int m, int d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = (int)(y - era * 400);
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* Equation of time (minutes) and declination (radians) at t. */
static void solar(time_t t, double *eqtime, double *decl)
{
    const double days = (double)t / 86400.0;
    const int64_t day = (int64_t)floor(days);
    /* Fractional year from the day of the year. */
    int64_t z = day + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = (int)(yoe + era * 400);
    const int64_t doy_mar = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int mp = (int)((5 * doy_mar + 2) / 153);
    const int m = mp + (mp < 10 ? 3 : -9);
    y += m <= 2;
    const double jan1 = (double)sun_days(y, 1, 1);
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    const double g = 2.0 * M_PI / (leap ? 366.0 : 365.0) * (days - jan1);

    *eqtime = 229.18 * (0.000075 + 0.001868 * cos(g) - 0.032077 * sin(g) - 0.014615 * cos(2 * g) -
                        0.040849 * sin(2 * g));
    *decl = 0.006918 - 0.399912 * cos(g) + 0.070257 * sin(g) - 0.006758 * cos(2 * g) + 0.000907 * sin(2 * g) -
            0.002697 * cos(3 * g) + 0.00148 * sin(3 * g);
}

double sun_elevation(time_t t, double lat, double lon)
{
    double eq, decl;
    solar(t, &eq, &decl);
    const double utc_min = fmod((double)t, 86400.0) / 60.0;
    const double tst = utc_min + eq + 4.0 * lon;                /* true solar time, minutes */
    const double ha = (tst / 4.0 - 180.0) * RAD;
    const double phi = lat * RAD;
    const double s = sin(phi) * sin(decl) + cos(phi) * cos(decl) * cos(ha);
    return asin(s < -1 ? -1 : s > 1 ? 1 : s) / RAD;
}

/* Minutes after UTC midnight of `day0` (seconds) at which the sun is at `elev`, before (sign -1)
 * or after (+1) solar noon. Iterated twice so declination and equation of time fit the moment. */
static bool crossing(time_t day0, double lat, double lon, double elev, int sign, double *minutes)
{
    double m = 720.0 - 4.0 * lon;
    for (int i = 0; i < 3; i++) {
        double eq, decl;
        solar(day0 + (time_t)(m * 60.0), &eq, &decl);
        const double phi = lat * RAD;
        const double c = (sin(elev * RAD) - sin(phi) * sin(decl)) / (cos(phi) * cos(decl));
        if (c < -1.0 || c > 1.0) {
            *minutes = c;               /* the caller only looks at the sign */
            return false;
        }
        const double ha = acos(c) / RAD;
        m = 720.0 - 4.0 * lon - eq + sign * 4.0 * ha;
    }
    *minutes = m;
    return true;
}

sun_cross_t sun_crossing(int y, int mo, int d, double lat, double lon, double elevation)
{
    sun_cross_t r = { 0 };
    const time_t day0 = (time_t)(sun_days(y, mo, d) * 86400);
    double rise, set;
    const bool ok_r = crossing(day0, lat, lon, elevation, -1, &rise);
    const bool ok_s = crossing(day0, lat, lon, elevation, +1, &set);
    if (!ok_r || !ok_s) {
        /* c < -1: always above, c > 1: always below. */
        if ((!ok_r ? rise : set) < -1.0) {
            r.up_all_day = true;
        } else {
            r.down_all_day = true;
        }
        return r;
    }
    r.rise = day0 + (time_t)lround(rise * 60.0);
    r.set = day0 + (time_t)lround(set * 60.0);
    return r;
}
