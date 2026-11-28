// Host tests for the FoloTravel itinerary engine: main/travel_time.c,
// travel_text.c, travel_json.c, travel_service.c, travel_nav.c, travel_sync.c.
// Run from the repository root (it reads main/travel_sample_trip.json).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "travel_json.h"
#include "travel_model.h"
#include "travel_nav.h"
#include "travel_service.h"
#include "travel_sync.h"
#include "travel_text.h"
#include "travel_time.h"

static char s_sample[TRAVEL_JSON_MAX];
static size_t s_sample_len;
static travel_state_t s_state;      // the "device"
static travel_trip_t s_trip;        // scratch trip for small documents
static char s_buf[TRAVEL_JSON_MAX];

// Japan time (UTC+9) -> UTC minutes since 1970.
static int32_t jst(int y, int mo, int d, int h, int mi) {
    return travel_days_from_civil(y, mo, d) * 1440 + h * 60 + mi - 540;
}

static travel_ctx_t at(const travel_trip_t *t, const travel_marks_t *m, int32_t now) {
    travel_ctx_t c = { .trip = t, .marks = m, .now = now, .now_valid = true };
    return c;
}

static int find(const travel_trip_t *t, const char *id) {
    for (int i = 0; i < t->act_count; i++) {
        if (strcmp(travel_str(t, t->acts[i].id), id) == 0) return i;
    }
    assert(!"activity id not found");
    return -1;
}

static bool parse(const char *json, travel_err_t *err) {
    return travel_json_parse(json, strlen(json), &s_trip, err);
}

// Wraps a "days" array body into a minimal valid document.
static const char *doc(const char *days) {
    static char out[4096];
    snprintf(out, sizeof(out),
             "{\"schema_version\":1,\"trip\":{\"id\":\"t\",\"name\":\"T\",\"timezone\":\"Asia/Tokyo\","
             "\"start_date\":\"2027-01-06\",\"end_date\":\"2027-01-12\"},\"days\":[%s]}", days);
    return out;
}

static void test_time(void) {
    assert(travel_days_from_civil(1970, 1, 1) == 0);
    assert(travel_days_from_civil(2000, 3, 1) == 11017);
    int y, m, d;
    travel_civil_from_days(travel_days_from_civil(2027, 1, 8), &y, &m, &d);
    assert(y == 2027 && m == 1 && d == 8);
    travel_civil_from_days(travel_days_from_civil(2028, 2, 29), &y, &m, &d);
    assert(y == 2028 && m == 2 && d == 29);
    assert(travel_weekday(travel_days_from_civil(2027, 1, 8)) == 5);   // Friday
    assert(travel_floor_div(-1, 1440) == -1 && travel_floor_mod(-1, 1440) == 1439);

    int32_t days;
    assert(travel_parse_date("2027-01-08", &days) && days == travel_days_from_civil(2027, 1, 8));
    assert(!travel_parse_date("2027-02-30", &days));
    assert(!travel_parse_date("2027-13-01", &days));
    assert(!travel_parse_date("2027-1-8", &days));
    assert(!travel_parse_date("08/01/2027", &days));

    int32_t min;
    bool plain;
    int32_t day = travel_days_from_civil(2027, 1, 9);
    assert(travel_parse_time("09:32", day, &min, &plain) && min == 572 && plain);
    assert(travel_parse_time("09:32:30", day, &min, &plain) && min == 572);
    assert(travel_parse_time("24:30", day, &min, &plain) && min == 1470 && plain);   // after midnight
    assert(travel_parse_time("2027-01-10T00:30", day, &min, &plain) && min == 1470 && !plain);
    assert(travel_parse_time("2027-01-08T23:50:00", day, &min, &plain) && min == -10);
    assert(!travel_parse_time("9:32", day, &min, &plain));
    assert(!travel_parse_time("09:60", day, &min, &plain));
    assert(!travel_parse_time("48:00", day, &min, &plain));
    assert(!travel_parse_time("2027-01-20T10:00", day, &min, &plain));   // too far from its day
    assert(!travel_parse_time("soon", day, &min, &plain));

    int16_t off;
    assert(travel_tz_offset("Asia/Tokyo", &off) && off == 540);
    assert(!travel_tz_offset("Europe/Paris", &off));   // DST zones need an explicit offset

    char s[24];
    travel_fmt_hm(s, sizeof(s), 572);
    assert(strcmp(s, "09:32") == 0);
    travel_fmt_hm(s, sizeof(s), 1470);
    assert(strcmp(s, "00:30") == 0);
    travel_fmt_duration(s, sizeof(s), 0);
    assert(strcmp(s, "now") == 0);
    travel_fmt_duration(s, sizeof(s), 34);
    assert(strcmp(s, "34 min") == 0);
    travel_fmt_duration(s, sizeof(s), 84);
    assert(strcmp(s, "1h 24m") == 0);
    travel_fmt_duration(s, sizeof(s), 120);
    assert(strcmp(s, "2h") == 0);
    travel_fmt_duration(s, sizeof(s), 1440 * 2 + 300);
    assert(strcmp(s, "2d 5h") == 0);
    travel_fmt_date(s, sizeof(s), travel_days_from_civil(2027, 1, 8));
    assert(strcmp(s, "JAN 8") == 0);
    travel_fmt_date_dow(s, sizeof(s), travel_days_from_civil(2027, 1, 8));
    assert(strcmp(s, "FRI JAN 8") == 0);
}

static bool has_arrow_only(uint32_t cp, void *ctx) {
    (void)ctx;
    return cp == TRAVEL_ARROW_CP;
}

static void test_text(void) {
    char out[64];
    travel_text_for_font("Toya \xE2\x86\x92 Hakodate", out, sizeof(out), NULL, NULL);
    assert(strcmp(out, "Toya -> Hakodate") == 0);
    travel_text_for_font("Toya \xE2\x86\x92 Hakodate", out, sizeof(out), has_arrow_only, NULL);
    assert(strcmp(out, "Toya \xEF\x81\x94 Hakodate") == 0);
    travel_text_for_font("Z\xC3\xBCrich \xE2\x80\x93 caf\xC3\xA9\xE2\x80\xA6", out, sizeof(out), NULL, NULL);
    assert(strcmp(out, "Zurich - cafe...") == 0);
    travel_text_for_font("\xE5\xB0\x8F\xE6\xA8\xBD\xE9\x81\x8B\xE6\xB2\xB3 Canal", out, sizeof(out), NULL, NULL);
    assert(strcmp(out, "? Canal") == 0);              // one '?' for the whole kanji run
    travel_text_for_font("line1\nline2\ttab", out, sizeof(out), NULL, NULL);
    assert(strcmp(out, "line1\nline2 tab") == 0);
    travel_text_for_font("bad \xE2\x86 byte", out, sizeof(out), NULL, NULL);
    assert(strcmp(out, "bad ? byte") == 0);
    travel_text_for_font("abcdef", out, 4, NULL, NULL);
    assert(strcmp(out, "abc") == 0);
    travel_text_for_font(NULL, out, sizeof(out), NULL, NULL);
    assert(out[0] == '\0');
}

static void test_json_sample(void) {
    travel_err_t err;
    assert(travel_json_parse(s_sample, s_sample_len, &s_trip, &err));
    const travel_trip_t *t = &s_trip;
    assert(t->loaded && t->schema_version == 1);
    assert(strcmp(travel_str(t, t->name), "Hokkaido 2027") == 0);
    assert(strcmp(travel_str(t, t->home_currency), "AUD") == 0);
    assert(strcmp(travel_str(t, t->destination_currency), "JPY") == 0);
    assert(t->utc_offset_min == 540);
    assert(t->day_count == 7 && t->act_count == 51);
    assert(t->start_date == travel_days_from_civil(2027, 1, 6));
    static const int COUNTS[7] = { 5, 7, 9, 9, 7, 8, 6 };
    for (int d = 0; d < 7; d++) {
        assert(t->days[d].date == t->start_date + d);
        assert(t->days[d].count == COUNTS[d]);
        assert(t->days[d].utc_offset_min == 540);
    }
    // More than one place on a day.
    assert(strcmp(travel_str(t, t->days[3].primary_location), "Toyako") == 0);
    assert(strcmp(travel_str(t, t->days[3].route), "Sapporo > Toyako") == 0);
    assert(t->days[1].route == 0);

    const travel_activity_t *train = &t->acts[find(t, "act-002")];
    assert(train->type == TRAVEL_TYPE_TRAIN && train->status == TRAVEL_ST_AUTO);
    assert(train->start_min == 617 && train->end_min == 728 && train->leave_by_min == 580);
    assert(train->departure_min == 617 && train->arrival_min == 728);
    assert(strcmp(travel_str(t, train->origin), "Toya Station") == 0);
    assert(strcmp(travel_str(t, train->service_number), "10") == 0);
    assert(strcmp(travel_str(t, train->notes), "Reserved seat") == 0);
    assert(train->address == 0 && !(train->flags & TRAVEL_ACT_HAS_COORDS));   // optional fields stay empty

    const travel_activity_t *canal = &t->acts[find(t, "d3-canal")];
    assert((canal->flags & TRAVEL_ACT_HAS_COORDS) && canal->lat_e5 == 4319900 && canal->lon_e5 == 14100400);
    assert(t->acts[find(t, "d3-cafe")].status == TRAVEL_ST_CANCELLED);
    assert(t->acts[find(t, "d2-moiwa")].status == TRAVEL_ST_CHANGED);
    // Ends after midnight; unscheduled entries sort last.
    const travel_activity_t *walk = &t->acts[find(t, "d6-nightwalk")];
    assert(walk->start_min == 1395 && walk->end_min == 1460);
    assert(find(t, "d4-gifts") == t->days[3].first + t->days[3].count - 1);
    assert(t->acts[find(t, "d4-gifts")].start_min == TRAVEL_NO_MIN);
    assert(t->pool_used < TRAVEL_POOL_SIZE * 3 / 4);   // the sample leaves headroom
}

static void test_json_rules(void) {
    travel_err_t err;
    // Out-of-order days and activities are sorted; "date" may follow "activities".
    assert(parse(doc("{\"activities\":[{\"title\":\"B\",\"start_time\":\"12:00\"},{\"title\":\"A\",\"start_time\":\"08:00\"}],"
                     "\"date\":\"2027-01-08\"},{\"date\":\"2027-01-07\",\"activities\":[]}"), &err));
    assert(s_trip.day_count == 2 && s_trip.days[0].count == 0 && s_trip.days[1].count == 2);
    assert(strcmp(travel_str(&s_trip, s_trip.acts[s_trip.days[1].first].title), "A") == 0);
    assert(s_trip.acts[s_trip.days[1].first].day == 1);

    // Unknown keys (also nested) are ignored; escapes are decoded; null = absent.
    assert(parse(doc("{\"date\":\"2027-01-08\",\"weather\":{\"t\":[1,2,{\"x\":null}]},\"activities\":[{\"title\":\"Caf\\u00e9 \\\"A\\\"\","
                     "\"future\":true,\"notes\":null,\"type\":\"spaceship\",\"start_time\":\"10:00\"}]}"), &err));
    assert(strcmp(travel_str(&s_trip, s_trip.acts[0].title), "Caf\xC3\xA9 \"A\"") == 0);
    assert(s_trip.acts[0].type == TRAVEL_TYPE_OTHER && s_trip.acts[0].notes == 0);

    // A transport record with only scheduled times; a day with its own offset.
    assert(parse(doc("{\"date\":\"2027-01-08\",\"utc_offset_minutes\":480,\"activities\":[{\"type\":\"bus\","
                     "\"scheduled_departure\":\"23:40\",\"scheduled_arrival\":\"00:25\",\"leave_by\":\"23:10\"}]}"), &err));
    assert(s_trip.acts[0].start_min == 1420 && s_trip.acts[0].end_min == 1465 && s_trip.acts[0].leave_by_min == 1390);
    assert(travel_act_start(&s_trip, 0) == travel_days_from_civil(2027, 1, 8) * 1440 + 1420 - 480);

    // An empty trip is still a trip.
    assert(parse(doc(""), &err) && s_trip.loaded && s_trip.day_count == 0);

    static const char *const BAD[] = {
        "",
        "not json",
        "[]",
        "{\"schema_version\":1}",
        "{\"trip\":{\"id\":\"t\",\"name\":\"T\",\"timezone\":\"UTC\",\"start_date\":\"2027-01-06\",\"end_date\":\"2027-01-12\"},\"days\":[]}",
        "{\"schema_version\":2,\"trip\":{\"id\":\"t\",\"name\":\"T\",\"timezone\":\"UTC\",\"start_date\":\"2027-01-06\",\"end_date\":\"2027-01-12\"},\"days\":[]}",
        "{\"schema_version\":1,\"trip\":{\"id\":\"t\",\"timezone\":\"UTC\",\"start_date\":\"2027-01-06\",\"end_date\":\"2027-01-12\"},\"days\":[]}",
        "{\"schema_version\":1,\"trip\":{\"id\":\"t\",\"name\":\"T\",\"timezone\":\"Europe/Paris\",\"start_date\":\"2027-01-06\",\"end_date\":\"2027-01-12\"},\"days\":[]}",
        "{\"schema_version\":1,\"trip\":{\"id\":\"t\",\"name\":\"T\",\"timezone\":\"UTC\",\"start_date\":\"2027-01-12\",\"end_date\":\"2027-01-06\"},\"days\":[]}",
        "{\"schema_version\":1,\"trip\":{\"id\":\"t\",\"name\":\"T\",\"timezone\":\"UTC\",\"start_date\":\"2027-01-06\",\"end_date\":\"2027-01-12\"},\"days\":[]} x",
        "{\"schema_version\":1,\"trip\":{\"id\":\"t\",\"name\":\"T\",\"timezone\":\"UTC\",\"start_date\":\"2027-01-06\",\"end_date\":\"2027-01-12\"},\"days\":[],}",
    };
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        s_trip.loaded = true;
        assert(!parse(BAD[i], &err));
        assert(err.msg != NULL && !s_trip.loaded && s_trip.day_count == 0);
    }
    static const char *const BAD_DAYS[] = {
        "{\"activities\":[]}",                                                             // no date
        "{\"date\":\"2027-01-08\"},{\"date\":\"2027-01-08\"}",                             // duplicate date
        "{\"date\":\"2027-01-08\",\"activities\":[{\"title\":\"A\",\"start_time\":\"25:99\"}]}",
        "{\"date\":\"2027-01-08\",\"activities\":[{\"start_time\":\"10:00\"}]}",           // nothing to show
        "{\"date\":\"2027-01-08\",\"activities\":[{\"title\":\"A\",\"start_time\":\"2027-01-08T10:00\",\"end_time\":\"2027-01-08T09:00\"}]}",
        "{\"date\":\"2027-01-08\",\"activities\":[{\"title\":\"A\",\"latitude\":123,\"longitude\":0}]}",
        "{\"date\":\"2027-01-08\",\"activities\":[{\"title\":\"unterminated}]}",
        "{\"date\":\"2027-01-08\",\"utc_offset_minutes\":9000}",
    };
    for (size_t i = 0; i < sizeof(BAD_DAYS) / sizeof(BAD_DAYS[0]); i++) {
        assert(!parse(doc(BAD_DAYS[i]), &err) && err.msg != NULL && !s_trip.loaded);
    }
    assert(!travel_json_parse(NULL, 0, &s_trip, &err));
    assert(!travel_json_parse(s_sample, s_sample_len - 20, &s_trip, &err));   // cut short in transit

    // Device limits are refused, never overflowed.
    static char big[TRAVEL_JSON_MAX + 4096];
    size_t n = (size_t)snprintf(big, sizeof(big), "{\"date\":\"2027-01-08\",\"activities\":[");
    for (int i = 0; i < TRAVEL_MAX_ACTS + 1; i++) {
        n += (size_t)snprintf(big + n, sizeof(big) - n, "%s{\"title\":\"A\"}", i ? "," : "");
    }
    snprintf(big + n, sizeof(big) - n, "]}");
    static char wrapped[TRAVEL_JSON_MAX + 8192];
    snprintf(wrapped, sizeof(wrapped),
             "{\"schema_version\":1,\"trip\":{\"id\":\"t\",\"name\":\"T\",\"timezone\":\"UTC\","
             "\"start_date\":\"2027-01-06\",\"end_date\":\"2027-01-12\"},\"days\":[%s]}", big);
    assert(!travel_json_parse(wrapped, strlen(wrapped), &s_trip, &err));
    assert(strstr(err.msg, "too many activities"));

    n = (size_t)snprintf(big, sizeof(big), "{\"date\":\"2027-01-08\",\"activities\":[{\"title\":\"A\",\"notes\":\"");
    memset(big + n, 'x', TRAVEL_POOL_SIZE);
    snprintf(big + n + TRAVEL_POOL_SIZE, sizeof(big) - n - TRAVEL_POOL_SIZE, "\"}]}");
    snprintf(wrapped, sizeof(wrapped),
             "{\"schema_version\":1,\"trip\":{\"id\":\"t\",\"name\":\"T\",\"timezone\":\"UTC\","
             "\"start_date\":\"2027-01-06\",\"end_date\":\"2027-01-12\"},\"days\":[%s]}", big);
    assert(!travel_json_parse(wrapped, strlen(wrapped), &s_trip, &err));
    assert(strstr(err.msg, "device limit"));
}

static void test_now_logic(void) {
    travel_err_t err;
    assert(travel_json_parse(s_sample, s_sample_len, &s_trip, &err));
    const travel_trip_t *t = &s_trip;
    travel_marks_t marks;
    memset(&marks, 0, sizeof(marks));
    travel_ctx_t c;
    travel_now_t n;

    // Otaru day, 14:26: between the museum and Sakaimachi Street (the cancelled cafe is skipped).
    c = at(t, &marks, jst(2027, 1, 8, 14, 26));
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_BETWEEN && n.today == 2);
    assert(n.act == find(t, "d3-sakaimachi") && n.minutes == 34);
    assert(n.then == find(t, "d3-dinner") && n.leave_in == TRAVEL_T_NONE);
    assert(travel_current_activity(&c) == -1);
    assert(travel_previous_activity(&c) == find(t, "d3-musicbox"));
    assert(travel_time_until_activity(&c, find(t, "d3-dinner")) == 214);
    assert(travel_act_status(&c, find(t, "d3-canal")) == TRAVEL_ST_COMPLETED);
    assert(travel_act_status(&c, find(t, "d3-cafe")) == TRAVEL_ST_CANCELLED);
    assert(travel_act_status(&c, find(t, "d3-dinner")) == TRAVEL_ST_UPCOMING);
    // A changed activity keeps its flag until it starts.
    assert(travel_act_status(&c, find(t, "d2-moiwa")) == TRAVEL_ST_COMPLETED);
    assert(travel_act_is_changed(t, find(t, "d2-moiwa")));
    c.now = jst(2027, 1, 7, 12, 0);
    assert(travel_act_status(&c, find(t, "d2-moiwa")) == TRAVEL_ST_CHANGED);

    // During an activity.
    c.now = jst(2027, 1, 8, 11, 22);
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_ACTIVE && n.act == find(t, "d3-canal") && n.minutes == 38);
    assert(n.then == find(t, "d3-lunch"));
    assert(travel_act_status(&c, n.act) == TRAVEL_ST_ACTIVE);

    // Before the first activity of the day.
    c.now = jst(2027, 1, 8, 7, 13);
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_NEXT && n.act == find(t, "d3-breakfast") && n.minutes == 47);

    // Transport day, 09:24: check-out (no end time) is over; leave_by is separate from the start.
    c.now = jst(2027, 1, 10, 9, 24);
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_BETWEEN && n.act == find(t, "act-002"));
    assert(n.minutes == 53 && n.leave_in == 16);
    assert(travel_time_until_departure(&c, n.act) == 16);
    assert(travel_act_end(t, find(t, "act-001")) == jst(2027, 1, 10, 9, 15));
    c.now = jst(2027, 1, 10, 9, 50);
    n = travel_now(&c);
    assert(n.act == find(t, "act-002") && n.leave_in == -10);   // should have left already

    // An activity without end time runs for an hour, or until the next one starts.
    assert(travel_act_end(t, find(t, "d2-breakfast")) == jst(2027, 1, 7, 9, 0));
    assert(travel_act_end(t, find(t, "d4-onsen")) == jst(2027, 1, 9, 21, 30));

    // Day finished: points at tomorrow.
    c.now = jst(2027, 1, 8, 21, 30);
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_DAY_DONE && n.done_today == 8 && n.total_today == 8);
    assert(n.next_day == 3 && n.days_until == 1 && n.act == find(t, "d4-checkout"));
    assert(travel_next_day_with_activities(t, t->days[2].date) == 3);

    // Activity that spans midnight is still "now" at 00:10 the next day.
    c.now = jst(2027, 1, 12, 0, 10);
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_ACTIVE && n.act == find(t, "d6-nightwalk") && n.minutes == 10 && n.today == 6);

    // Unscheduled entry: never "next", done when its day is over.
    c.now = jst(2027, 1, 9, 22, 0);
    assert(travel_act_status(&c, find(t, "d4-gifts")) == TRAVEL_ST_UPCOMING);
    assert(travel_next_activity(&c) == find(t, "act-001"));
    c.now = jst(2027, 1, 10, 0, 0);
    assert(travel_act_status(&c, find(t, "d4-gifts")) == TRAVEL_ST_COMPLETED);

    // Free time is shown while it runs but is never announced as "next".
    c.now = jst(2027, 1, 7, 15, 10);
    assert(travel_next_activity(&c) == find(t, "d2-shop"));
    c.now = jst(2027, 1, 7, 16, 0);
    assert(travel_current_activity(&c) == find(t, "d2-free"));

    // Before and after the trip.
    c.now = jst(2026, 12, 1, 9, 0);
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_BEFORE_TRIP && n.today == -1 && n.days_until == 36);
    assert(n.act == find(t, "d1-flight") && n.next_day == 0);
    assert(travel_previous_activity(&c) == -1);
    c.now = jst(2027, 1, 12, 19, 31);
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_TRIP_DONE && n.act == -1);
    c.now = jst(2027, 6, 1, 12, 0);
    assert(travel_now(&c).state == TRAVEL_NOW_TRIP_DONE && travel_today(&c) == -1);

    // Manually completed: the Now screen moves on.
    c.now = jst(2027, 1, 8, 14, 26);
    travel_mark_set(&marks, find(t, "d3-sakaimachi"), true);
    assert(travel_act_status(&c, find(t, "d3-sakaimachi")) == TRAVEL_ST_COMPLETED);
    assert(travel_now(&c).act == find(t, "d3-dinner"));
    c.now = jst(2027, 1, 8, 15, 30);                       // would be in progress
    assert(travel_current_activity(&c) == -1);
    travel_mark_set(&marks, find(t, "d3-sakaimachi"), false);
    assert(travel_current_activity(&c) == find(t, "d3-sakaimachi"));

    // No clock, no trip.
    c.now_valid = false;
    assert(travel_now(&c).state == TRAVEL_NOW_NO_CLOCK);
    assert(travel_act_status(&c, find(t, "d3-canal")) == TRAVEL_ST_UPCOMING);
    assert(travel_act_status(&c, find(t, "d3-cafe")) == TRAVEL_ST_CANCELLED);
    assert(travel_current_activity(&c) == -1 && travel_next_activity(&c) == -1 && travel_today(&c) == -1);
    memset(&s_trip, 0, sizeof(s_trip));
    c = at(&s_trip, NULL, jst(2027, 1, 8, 12, 0));
    assert(travel_now(&c).state == TRAVEL_NOW_NO_TRIP);
    assert(travel_saved_count(&s_trip) == 0 && travel_saved_at(&s_trip, 0) == -1);
    assert(travel_act_start(&s_trip, 0) == TRAVEL_T_NONE);
}

static void test_edge_cases(void) {
    travel_err_t err;
    travel_ctx_t c;
    travel_now_t n;

    // Overlap: the one that started last wins; missed entries are skipped.
    assert(parse(doc("{\"date\":\"2027-01-08\",\"activities\":["
                     "{\"id\":\"tour\",\"title\":\"City tour\",\"start_time\":\"09:00\",\"end_time\":\"17:00\"},"
                     "{\"id\":\"free\",\"type\":\"free_time\",\"start_time\":\"08:00\",\"end_time\":\"20:00\"},"
                     "{\"id\":\"lunch\",\"title\":\"Lunch\",\"start_time\":\"12:00\",\"end_time\":\"13:00\"},"
                     "{\"id\":\"gone\",\"title\":\"Missed bus\",\"start_time\":\"13:30\",\"status\":\"missed\"},"
                     "{\"id\":\"show\",\"title\":\"Show\",\"start_time\":\"18:00\",\"end_time\":\"19:00\"}]}"), &err));
    c = at(&s_trip, NULL, jst(2027, 1, 8, 12, 30));
    assert(travel_current_activity(&c) == find(&s_trip, "lunch"));
    c.now = jst(2027, 1, 8, 13, 10);
    assert(travel_current_activity(&c) == find(&s_trip, "tour"));
    assert(travel_next_activity(&c) == find(&s_trip, "show"));
    assert(travel_act_status(&c, find(&s_trip, "gone")) == TRAVEL_ST_MISSED);
    c.now = jst(2027, 1, 8, 17, 30);
    assert(travel_current_activity(&c) == find(&s_trip, "free"));   // only free time is left running
    assert(travel_now(&c).state == TRAVEL_NOW_ACTIVE);

    // A night bus listed under the 9th leaves at 00:30 on the 10th; the 10th itself is empty,
    // and the 11th is a day the trip does not list at all.
    assert(parse(doc("{\"date\":\"2027-01-09\",\"activities\":["
                     "{\"id\":\"dinner\",\"title\":\"Dinner\",\"start_time\":\"19:00\",\"end_time\":\"20:00\"},"
                     "{\"id\":\"bus\",\"type\":\"bus\",\"title\":\"Night bus\",\"start_time\":\"24:30\",\"end_time\":\"30:00\",\"leave_by\":\"23:45\"}]},"
                     "{\"date\":\"2027-01-10\",\"activities\":[]},"
                     "{\"date\":\"2027-01-12\",\"activities\":[{\"id\":\"last\",\"title\":\"Museum\",\"start_time\":\"10:00\",\"end_time\":\"11:00\"}]}"),
                 &err));
    c = at(&s_trip, NULL, jst(2027, 1, 9, 23, 0));
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_BETWEEN && n.act == find(&s_trip, "bus") && n.minutes == 90 && n.leave_in == 45);
    c.now = jst(2027, 1, 10, 0, 10);                        // after midnight: still the next thing to do
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_BETWEEN && n.act == find(&s_trip, "bus") && n.minutes == 20 && n.today == 1);
    c.now = jst(2027, 1, 10, 3, 0);
    assert(travel_now(&c).state == TRAVEL_NOW_ACTIVE);
    c.now = jst(2027, 1, 10, 9, 0);                         // a day with no activities
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_REST_DAY && n.today == 1 && n.total_today == 0);
    assert(n.next_day == 2 && n.days_until == 2 && n.act == find(&s_trip, "last"));
    c.now = jst(2027, 1, 11, 9, 0);                         // a date that is not in the trip
    n = travel_now(&c);
    assert(n.state == TRAVEL_NOW_REST_DAY && n.today == -1 && n.days_until == 1);
    assert(travel_day_for_date(&s_trip, travel_days_from_civil(2027, 1, 11)) == -1);
    assert(travel_next_day_with_activities(&s_trip, travel_days_from_civil(2027, 1, 9)) == 2);

    // Timezone change: the second day is in UTC+8, so 10:00 there is 11:00 in Japan.
    assert(parse(doc("{\"date\":\"2027-01-09\",\"activities\":[{\"id\":\"a\",\"title\":\"A\",\"start_time\":\"10:00\",\"end_time\":\"11:00\"}]},"
                     "{\"date\":\"2027-01-10\",\"utc_offset_minutes\":480,\"activities\":["
                     "{\"id\":\"b\",\"title\":\"B\",\"start_time\":\"10:00\",\"end_time\":\"11:00\"}]}"), &err));
    assert(travel_act_start(&s_trip, find(&s_trip, "b")) == jst(2027, 1, 10, 11, 0));
    c = at(&s_trip, NULL, jst(2027, 1, 10, 10, 30));
    assert(travel_next_activity(&c) == find(&s_trip, "b") && travel_now(&c).minutes == 30);
    int32_t date, minute;
    travel_local_time(&s_trip, c.now, &date, &minute);      // shown in that day's own time
    assert(date == travel_days_from_civil(2027, 1, 10) && minute == 9 * 60 + 30);
}

static void test_nav(void) {
    travel_err_t err;
    assert(travel_json_parse(s_sample, s_sample_len, &s_trip, &err));
    const travel_trip_t *t = &s_trip;
    travel_marks_t marks;
    memset(&marks, 0, sizeof(marks));
    travel_ctx_t c = at(t, &marks, jst(2027, 1, 8, 14, 26));
    travel_nav_t nav;
    travel_nav_result_t r;
    travel_nav_reset(&nav);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_NOW && !travel_nav_back(&nav));

    // NOW: DOWN opens the details of the activity on screen.
    r = travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    assert(r.changed && travel_nav_top(&nav)->view == TRAVEL_VIEW_DETAIL);
    assert(travel_nav_top(&nav)->arg == find(t, "d3-sakaimachi"));
    r = travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);             // mark done
    assert(r.toggle_done == find(t, "d3-sakaimachi"));
    assert(travel_nav_back(&nav) && travel_nav_top(&nav)->view == TRAVEL_VIEW_NOW);

    // NOW: UP opens today with the next activity preselected.
    travel_nav_key(&nav, &c, TRAVEL_KEY_UP, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_DAY && travel_nav_top(&nav)->arg == 2);
    assert(travel_nav_top(&nav)->sel == 6 && travel_nav_rows(&nav, &c) == 9);
    for (int i = 0; i < 20; i++) travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    assert(travel_nav_top(&nav)->sel == 8);                          // clamped, no wrap
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_DETAIL && travel_nav_top(&nav)->arg == find(t, "d3-train-back"));
    r = travel_nav_key(&nav, &c, TRAVEL_KEY_UP, true);               // hold UP: straight home
    assert(r.changed && nav.depth == 1 && travel_nav_top(&nav)->view == TRAVEL_VIEW_NOW);

    // Menu starts at Today. Down reaches Tomorrow, then Trip.
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_MENU && travel_nav_rows(&nav, &c) == 4);
    assert(travel_nav_top(&nav)->sel == TRAVEL_MENU_TODAY);
    travel_nav_key(&nav, &c, TRAVEL_KEY_UP, false);                  // already at the top
    assert(travel_nav_top(&nav)->sel == TRAVEL_MENU_TODAY);
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_DAY && travel_nav_top(&nav)->arg == 2);
    assert(travel_nav_back(&nav));
    travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    assert(travel_nav_top(&nav)->sel == TRAVEL_MENU_TOMORROW);
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_DAY && travel_nav_top(&nav)->arg == 3);
    assert(travel_nav_back(&nav));
    travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    assert(travel_nav_top(&nav)->sel == TRAVEL_MENU_TRIP);

    // Trip -> a day -> an activity, and all the way back with hold OK.
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_TRIP && travel_nav_rows(&nav, &c) == 7);
    assert(travel_nav_top(&nav)->sel == 2);                          // today is preselected
    travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_DAY && travel_nav_top(&nav)->arg == 4);
    assert(travel_nav_top(&nav)->date == travel_days_from_civil(2027, 1, 10) && travel_nav_top(&nav)->sel == 0);
    travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_DETAIL && travel_nav_top(&nav)->arg == find(t, "act-002"));
    assert(nav.depth == 5);
    for (int i = 0; i < 4; i++) {
        r = travel_nav_key(&nav, &c, TRAVEL_KEY_OK, true);
        assert(r.changed);
    }
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_NOW);
    r = travel_nav_key(&nav, &c, TRAVEL_KEY_OK, true);               // nothing left to go back to
    assert(!r.changed && !travel_nav_back(&nav));

    // Bookings is the last row. It opens a booking's details.
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    for (int i = 0; i < 4; i++) travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    assert(travel_nav_top(&nav)->sel == TRAVEL_MENU_SAVED);
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_SAVED);
    assert(travel_nav_rows(&nav, &c) == travel_saved_count(t) && travel_saved_count(t) == 10);
    assert(travel_saved_at(t, 0) == find(t, "d1-flight") && travel_saved_at(t, 10) == -1);
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_DETAIL && travel_nav_top(&nav)->arg == find(t, "d1-flight"));
    assert(travel_nav_back(&nav) && travel_nav_top(&nav)->view == TRAVEL_VIEW_SAVED);
    assert(travel_nav_back(&nav) && travel_nav_top(&nav)->view == TRAVEL_VIEW_MENU);
    assert(travel_nav_top(&nav)->sel == TRAVEL_MENU_SAVED);
    r = travel_nav_key(&nav, &c, TRAVEL_KEY_OK, true);
    assert(r.changed && nav.depth == 1 && travel_nav_top(&nav)->view == TRAVEL_VIEW_NOW);

    // Tomorrow on the last day, and a cancelled activity cannot be ticked.
    c.now = jst(2027, 1, 12, 10, 0);
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    travel_nav_top(&nav)->sel = TRAVEL_MENU_TOMORROW;
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_DAY && travel_nav_top(&nav)->arg == -1);
    assert(travel_nav_top(&nav)->date == travel_days_from_civil(2027, 1, 13) && travel_nav_rows(&nav, &c) == 0);
    r = travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);              // empty day: nothing to open
    assert(!r.changed && travel_nav_top(&nav)->view == TRAVEL_VIEW_DAY);
    travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    assert(travel_nav_top(&nav)->sel == 0);
    travel_nav_reset(&nav);
    nav.stack[nav.depth].view = TRAVEL_VIEW_DETAIL;
    nav.stack[nav.depth++].arg = (int16_t)find(t, "d3-cafe");
    r = travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    assert(r.toggle_done == -1);

    // No trip: the menu still opens each list, but there are no rows to open.
    memset(&s_trip, 0, sizeof(s_trip));
    travel_nav_reset(&nav);
    r = travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    assert(!r.changed && nav.depth == 1);
    travel_nav_key(&nav, &c, TRAVEL_KEY_UP, false);
    assert(travel_nav_top(&nav)->view == TRAVEL_VIEW_DAY && travel_nav_rows(&nav, &c) == 0);
    travel_nav_reset(&nav);
    travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
    const travel_view_t empty_views[] = {
        TRAVEL_VIEW_DAY, TRAVEL_VIEW_DAY, TRAVEL_VIEW_TRIP, TRAVEL_VIEW_SAVED,
    };
    for (int item = 0; item < TRAVEL_MENU_COUNT; item++) {
        assert(travel_nav_top(&nav)->sel == item);
        travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
        assert(travel_nav_top(&nav)->view == empty_views[item] && travel_nav_rows(&nav, &c) == 0);
        r = travel_nav_key(&nav, &c, TRAVEL_KEY_OK, false);
        assert(!r.changed && travel_nav_top(&nav)->view == empty_views[item]);
        assert(travel_nav_back(&nav) && travel_nav_top(&nav)->view == TRAVEL_VIEW_MENU);
        travel_nav_key(&nav, &c, TRAVEL_KEY_DOWN, false);
    }

    assert(travel_list_top(0, 0, 7, 9) == 0);
    assert(travel_list_top(8, 0, 7, 9) == 2);
    assert(travel_list_top(1, 2, 7, 9) == 1);
    assert(travel_list_top(3, 5, 7, 4) == 0);
}

// A RAM store standing in for the NVS partition.
static struct {
    char key[8];
    char data[TRAVEL_JSON_MAX];
    size_t len;
} s_ram[3];
static bool s_ram_fail_put;

static int ram_get(const char *key, void *buf, size_t cap) {
    for (int i = 0; i < 3; i++) {
        if (strcmp(s_ram[i].key, key) != 0) continue;
        if (!buf) return (int)s_ram[i].len;
        if (s_ram[i].len > cap) return -1;
        memcpy(buf, s_ram[i].data, s_ram[i].len);
        return (int)s_ram[i].len;
    }
    return 0;
}

static bool ram_del(const char *key) {
    for (int i = 0; i < 3; i++) {
        if (strcmp(s_ram[i].key, key) == 0) s_ram[i].key[0] = '\0';
    }
    return true;
}

static bool ram_put(const char *key, const void *data, size_t len) {
    if (s_ram_fail_put || len > sizeof(s_ram[0].data)) return false;
    ram_del(key);
    for (int i = 0; i < 3; i++) {
        if (s_ram[i].key[0]) continue;
        snprintf(s_ram[i].key, sizeof(s_ram[i].key), "%s", key);
        memcpy(s_ram[i].data, data, len);
        s_ram[i].len = len;
        return true;
    }
    return false;
}

static const travel_store_t RAM_STORE = { .get = ram_get, .put = ram_put, .del = ram_del };

static void test_sync(void) {
    travel_err_t err;
    travel_rx_t rx;
    const travel_store_t *store = &RAM_STORE;

    // First boot: nothing stored.
    assert(travel_load_trip(store, s_buf, sizeof(s_buf), &s_state, &err) == TRAVEL_LOAD_NONE);
    assert(!s_state.trip.loaded);

    // The phone sends trip.json in pieces.
    assert(!travel_rx_begin(&rx, s_buf, sizeof(s_buf), TRAVEL_JSON_MAX + 1, &err));
    assert(!travel_rx_write(&rx, "x", 1, &err));                     // no transfer open
    assert(travel_rx_begin(&rx, s_buf, sizeof(s_buf), s_sample_len, &err));
    for (size_t off = 0; off < s_sample_len; off += 200) {
        size_t n = s_sample_len - off < 200 ? s_sample_len - off : 200;
        assert(!travel_rx_complete(&rx));
        assert(travel_rx_write(&rx, s_sample + off, n, &err));
    }
    assert(travel_rx_complete(&rx));
    assert(travel_sync_trip(store, s_buf, rx.got, sizeof(s_buf), &s_state, 1799000000, &err));
    assert(s_state.trip.loaded && s_state.trip.act_count == 51 && s_state.meta.sync_epoch == 1799000000);
    assert(s_state.meta.length == s_sample_len && s_state.meta.crc == travel_crc32(s_sample, s_sample_len));

    // The user ticks an activity; then the device restarts.
    travel_mark_set(&s_state.marks, 12, true);
    assert(travel_save_marks(store, s_state.meta.crc, &s_state.marks));
    memset(&s_state, 0, sizeof(s_state));
    assert(travel_load_trip(store, s_buf, sizeof(s_buf), &s_state, &err) == TRAVEL_LOAD_OK);
    assert(s_state.trip.loaded && s_state.trip.day_count == 7 && s_state.meta.sync_epoch == 1799000000);
    assert(travel_mark_get(&s_state.marks, 12) && !travel_mark_get(&s_state.marks, 13));
    assert(strcmp(travel_str(&s_state.trip, s_state.trip.name), "Hokkaido 2027") == 0);

    // Malformed data is rejected and the trip on the device is untouched.
    const char *bad = "{\"schema_version\":1,\"trip\":{\"id\":\"x\"";
    memcpy(s_buf, bad, strlen(bad));
    assert(!travel_sync_trip(store, s_buf, strlen(bad), sizeof(s_buf), &s_state, 1799000500, &err));
    assert(err.msg != NULL);
    assert(s_state.trip.loaded && s_state.trip.act_count == 51 && s_state.meta.sync_epoch == 1799000000);
    assert(travel_mark_get(&s_state.marks, 12));
    const char *newer = "{\"schema_version\":3,\"trip\":{},\"days\":[]}";
    memcpy(s_buf, newer, strlen(newer));
    assert(!travel_sync_trip(store, s_buf, strlen(newer), sizeof(s_buf), &s_state, 0, &err));
    assert(strstr(err.msg, "schema_version") && s_state.trip.act_count == 51);

    // A storage failure also keeps the old trip.
    const char *other = doc("{\"date\":\"2027-01-08\",\"activities\":[{\"title\":\"Only one\",\"start_time\":\"10:00\"}]}");
    size_t other_len = strlen(other);
    memcpy(s_buf, other, other_len);
    s_ram_fail_put = true;
    assert(!travel_sync_trip(store, s_buf, other_len, sizeof(s_buf), &s_state, 0, &err));
    assert(strstr(err.msg, "storage") && s_state.trip.act_count == 51);
    s_ram_fail_put = false;

    // Syncing the same trip again keeps the marks; a different trip clears them.
    memcpy(s_buf, s_sample, s_sample_len);
    assert(travel_sync_trip(store, s_buf, s_sample_len, sizeof(s_buf), &s_state, 1799001000, &err));
    assert(travel_mark_get(&s_state.marks, 12) && s_state.meta.sync_epoch == 1799001000);
    memcpy(s_buf, other, other_len);
    assert(travel_sync_trip(store, s_buf, other_len, sizeof(s_buf), &s_state, 0, &err));
    assert(s_state.trip.act_count == 1 && !travel_mark_get(&s_state.marks, 12) && s_state.meta.sync_epoch == 0);
    memset(&s_state, 0, sizeof(s_state));
    assert(travel_load_trip(store, s_buf, sizeof(s_buf), &s_state, &err) == TRAVEL_LOAD_OK);
    assert(s_state.trip.act_count == 1 && !travel_mark_get(&s_state.marks, 12));

    // Stored bytes that no longer validate are not shown.
    assert(ram_put(TRAVEL_KEY_TRIP, "{oops", 5));
    assert(travel_load_trip(store, s_buf, sizeof(s_buf), &s_state, &err) == TRAVEL_LOAD_INVALID);
    assert(!s_state.trip.loaded && err.msg != NULL);
    assert(travel_load_trip(store, s_buf, 3, &s_state, &err) == TRAVEL_LOAD_ERROR);

    assert(travel_erase_trip(store, &s_state));
    assert(travel_load_trip(store, s_buf, sizeof(s_buf), &s_state, &err) == TRAVEL_LOAD_NONE);

    // Transfer framing.
    assert(travel_rx_begin(&rx, s_buf, sizeof(s_buf), 4, &err));
    assert(travel_rx_write(&rx, "ab", 2, &err) && !travel_rx_complete(&rx));
    assert(!travel_rx_write(&rx, "cde", 3, &err) && !travel_rx_complete(&rx));   // more than announced
    uint8_t out[8];
    assert(travel_b64_decode("Zm9vYmFy", out, sizeof(out)) == 6 && memcmp(out, "foobar", 6) == 0);
    assert(travel_b64_decode("Zm9vYg==", out, sizeof(out)) == 4 && memcmp(out, "foob", 4) == 0);
    assert(travel_b64_decode("Zm9v", out, 2) == -1);
    assert(travel_b64_decode("Zm9v!", out, sizeof(out)) == -1);
    assert(travel_b64_decode("Zg==x", out, sizeof(out)) == -1);
    assert(travel_crc32("123456789", 9) == 0xCBF43926u);
}

int main(void) {
    FILE *f = fopen("main/travel_sample_trip.json", "rb");
    if (!f) {
        fprintf(stderr, "run from the repository root: main/travel_sample_trip.json not found\n");
        return 1;
    }
    s_sample_len = fread(s_sample, 1, sizeof(s_sample), f);
    fclose(f);
    assert(s_sample_len > 0 && s_sample_len < sizeof(s_sample));

    test_time();
    test_text();
    test_json_sample();
    test_json_rules();
    test_now_logic();
    test_edge_cases();
    test_nav();
    test_sync();
    printf("test_travel: OK\n");
    return 0;
}
