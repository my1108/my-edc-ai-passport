// main/travel_time.h - civil-date arithmetic, time parsing, and formatting for
// the itinerary. Pure C (host tests: tests/test_travel.c).
//
// The itinerary never compares "HH:MM" strings. Dates are day numbers since
// 1970-01-01, times are minutes, and an instant is "UTC minutes since 1970".
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Proleptic Gregorian calendar; month 1..12, day 1..31.
int32_t travel_days_from_civil(int year, int month, int day);
void travel_civil_from_days(int32_t days, int *year, int *month, int *day);
// 0 = Sunday .. 6 = Saturday.
int travel_weekday(int32_t days);

// Floor division/modulo, so instants before a day boundary land on the right day.
int32_t travel_floor_div(int32_t a, int32_t b);
int32_t travel_floor_mod(int32_t a, int32_t b);

// Strict "YYYY-MM-DD" (years 2000..2199, real calendar dates only).
bool travel_parse_date(const char *s, int32_t *days);

// Parses an activity time relative to `day_date`:
//   "HH:MM" or "HH:MM:SS"      hours 00..47 (24+ = after midnight, as printed
//                              on Japanese night timetables); *plain = true
//   "YYYY-MM-DDTHH:MM[:SS]"    an explicit local date and time; *plain = false
// Returns minutes from 00:00 of day_date (may be negative or above 1440).
// Rejects anything further than one day before or two days after day_date.
bool travel_parse_time(const char *s, int32_t day_date, int32_t *minutes, bool *plain);

// UTC offset for an IANA zone without daylight saving (a small built-in table,
// e.g. "Asia/Tokyo" -> 540). Zones with DST are not listed on purpose: the
// trip must then carry utc_offset_minutes.
bool travel_tz_offset(const char *iana, int16_t *offset_min);

// "09:05". Any minute count is reduced to a time of day, so 1470 -> "00:30".
void travel_fmt_hm(char *out, size_t size, int32_t minutes);
// "now", "34 min", "2h", "1h 24m", "3d", "2d 5h". Negative counts as 0.
void travel_fmt_duration(char *out, size_t size, int32_t minutes);
// "JAN 8"
void travel_fmt_date(char *out, size_t size, int32_t days);
// "FRI JAN 8"
void travel_fmt_date_dow(char *out, size_t size, int32_t days);
