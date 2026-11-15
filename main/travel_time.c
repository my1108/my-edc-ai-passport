// main/travel_time.c - see travel_time.h.
#include "travel_time.h"

#include <stdio.h>
#include <string.h>

// Civil-date conversions after Howard Hinnant's public-domain algorithms.
int32_t travel_days_from_civil(int year, int month, int day) {
    year -= month <= 2;
    int era = (year >= 0 ? year : year - 399) / 400;
    int yoe = year - era * 400;
    int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int32_t)(era * 146097 + doe - 719468);
}

void travel_civil_from_days(int32_t days, int *year, int *month, int *day) {
    int z = (int)days + 719468;
    int era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = z - era * 146097;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    int d = doy - (153 * mp + 2) / 5 + 1;
    int m = mp < 10 ? mp + 3 : mp - 9;
    if (year) *year = yoe + era * 400 + (m <= 2);
    if (month) *month = m;
    if (day) *day = d;
}

int32_t travel_floor_div(int32_t a, int32_t b) {
    int32_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
    return q;
}

int32_t travel_floor_mod(int32_t a, int32_t b) {
    return a - travel_floor_div(a, b) * b;
}

int travel_weekday(int32_t days) {
    return (int)travel_floor_mod(days + 4, 7);   // 1970-01-01 was a Thursday
}

// Reads exactly `n` decimal digits.
static bool digits(const char *s, int n, int *out) {
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return true;
}

static bool parse_date_n(const char *s, int32_t *days) {
    int y, m, d;
    if (!digits(s, 4, &y) || s[4] != '-' || !digits(s + 5, 2, &m) || s[7] != '-' || !digits(s + 8, 2, &d)) {
        return false;
    }
    if (y < 2000 || y > 2199 || m < 1 || m > 12 || d < 1) return false;
    int32_t n = travel_days_from_civil(y, m, d);
    int y2, m2, d2;
    travel_civil_from_days(n, &y2, &m2, &d2);
    if (y2 != y || m2 != m || d2 != d) return false;   // e.g. Feb 30
    *days = n;
    return true;
}

bool travel_parse_date(const char *s, int32_t *days) {
    if (!s || strlen(s) != 10) return false;
    return parse_date_n(s, days);
}

// "HH:MM" or "HH:MM:SS" (seconds are dropped).
static bool parse_hm(const char *s, int max_hour, int32_t *minutes) {
    size_t len = strlen(s);
    int h, m, sec;
    if (len != 5 && len != 8) return false;
    if (!digits(s, 2, &h) || s[2] != ':' || !digits(s + 3, 2, &m)) return false;
    if (len == 8 && (s[5] != ':' || !digits(s + 6, 2, &sec) || sec > 59)) return false;
    if (h > max_hour || m > 59) return false;
    *minutes = h * 60 + m;
    return true;
}

bool travel_parse_time(const char *s, int32_t day_date, int32_t *minutes, bool *plain) {
    if (!s) return false;
    size_t len = strlen(s);
    int32_t hm;
    if (len >= 16 && s[10] == 'T') {
        int32_t date;
        if (!parse_date_n(s, &date) || !parse_hm(s + 11, 23, &hm)) return false;
        int32_t delta = date - day_date;
        if (delta < -1 || delta > 2) return false;
        *minutes = delta * 1440 + hm;
        if (plain) *plain = false;
        return true;
    }
    if (!parse_hm(s, 47, &hm)) return false;
    *minutes = hm;
    if (plain) *plain = true;
    return true;
}

bool travel_tz_offset(const char *iana, int16_t *offset_min) {
    static const struct {
        const char *name;
        int16_t offset;
    } ZONES[] = {
        { "UTC", 0 },                  { "Etc/UTC", 0 },
        { "Asia/Tokyo", 540 },         { "Asia/Seoul", 540 },
        { "Asia/Shanghai", 480 },      { "Asia/Hong_Kong", 480 },
        { "Asia/Taipei", 480 },        { "Asia/Singapore", 480 },
        { "Asia/Kuala_Lumpur", 480 },  { "Asia/Manila", 480 },
        { "Australia/Perth", 480 },    { "Asia/Bangkok", 420 },
        { "Asia/Ho_Chi_Minh", 420 },   { "Asia/Jakarta", 420 },
        { "Asia/Kolkata", 330 },       { "Asia/Dubai", 240 },
        { "Australia/Brisbane", 600 }, { "Pacific/Honolulu", -600 },
    };
    if (!iana) return false;
    for (size_t i = 0; i < sizeof(ZONES) / sizeof(ZONES[0]); i++) {
        if (strcmp(iana, ZONES[i].name) == 0) {
            *offset_min = ZONES[i].offset;
            return true;
        }
    }
    return false;
}

void travel_fmt_hm(char *out, size_t size, int32_t minutes) {
    int32_t m = travel_floor_mod(minutes, 1440);
    snprintf(out, size, "%02d:%02d", (int)(m / 60), (int)(m % 60));
}

void travel_fmt_duration(char *out, size_t size, int32_t minutes) {
    if (minutes < 1) {
        snprintf(out, size, "now");
    } else if (minutes < 60) {
        snprintf(out, size, "%d min", (int)minutes);
    } else if (minutes < 1440) {
        if (minutes % 60 == 0) {
            snprintf(out, size, "%dh", (int)(minutes / 60));
        } else {
            snprintf(out, size, "%dh %02dm", (int)(minutes / 60), (int)(minutes % 60));
        }
    } else {
        int d = (int)(minutes / 1440), h = (int)(minutes % 1440 / 60);
        if (h == 0) {
            snprintf(out, size, "%dd", d);
        } else {
            snprintf(out, size, "%dd %dh", d, h);
        }
    }
}

static const char *const MONTHS[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                        "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
static const char *const DAYS[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };

void travel_fmt_date(char *out, size_t size, int32_t days) {
    int m, d;
    travel_civil_from_days(days, NULL, &m, &d);
    snprintf(out, size, "%s %d", MONTHS[m - 1], d);
}

void travel_fmt_date_dow(char *out, size_t size, int32_t days) {
    int m, d;
    travel_civil_from_days(days, NULL, &m, &d);
    snprintf(out, size, "%s %s %d", DAYS[travel_weekday(days)], MONTHS[m - 1], d);
}
