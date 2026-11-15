// main/travel_json.c - see travel_json.h.
#include "travel_json.h"

#include <stdlib.h>
#include <string.h>

#include "travel_time.h"

#define MAX_DEPTH      12
#define NO_OFFSET      INT16_MIN   // day without its own UTC offset (until finish())

typedef struct {
    const char *p;
    const char *end;
    const char *base;
    travel_trip_t *t;
    travel_err_t *err;
    int depth;
    bool have_offset;    // trip.utc_offset_minutes was given
} cur_t;

static bool fail(cur_t *c, const char *msg) {
    if (c->err && !c->err->msg) {
        c->err->msg = msg;
        c->err->offset = (size_t)(c->p - c->base);
    }
    return false;
}

static int peek(cur_t *c) {
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\n' || *c->p == '\r')) c->p++;
    return c->p < c->end ? (unsigned char)*c->p : -1;
}

static bool expect(cur_t *c, char ch) {
    if (peek(c) != (unsigned char)ch) return fail(c, "malformed JSON");
    c->p++;
    return true;
}

static bool literal(cur_t *c, const char *word) {
    size_t n = strlen(word);
    peek(c);
    if ((size_t)(c->end - c->p) < n || memcmp(c->p, word, n) != 0) return fail(c, "malformed JSON");
    c->p += n;
    return true;
}

static bool hex4(cur_t *c, uint32_t *out) {
    if (c->end - c->p < 4) return fail(c, "bad \\u escape");
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        char h = *c->p++;
        v <<= 4;
        if (h >= '0' && h <= '9') v |= (uint32_t)(h - '0');
        else if (h >= 'a' && h <= 'f') v |= (uint32_t)(h - 'a' + 10);
        else if (h >= 'A' && h <= 'F') v |= (uint32_t)(h - 'A' + 10);
        else return fail(c, "bad \\u escape");
    }
    *out = v;
    return true;
}

static size_t utf8_put(uint32_t cp, char *o) {
    if (cp < 0x80) {
        o[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        o[0] = (char)(0xC0 | (cp >> 6));
        o[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        o[0] = (char)(0xE0 | (cp >> 12));
        o[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        o[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    o[0] = (char)(0xF0 | (cp >> 18));
    o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    o[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

// Decodes a JSON string into dst (always NUL-terminated; cap >= 1). When it
// does not fit: `truncate` keeps what fits (used for keys and skipped values),
// otherwise it is an error.
static bool read_string(cur_t *c, char *dst, size_t cap, bool truncate, size_t *out_len) {
    if (!expect(c, '"')) return false;
    size_t n = 0;
    bool full = false;
    for (;;) {
        if (c->p >= c->end) return fail(c, "unterminated string");
        unsigned char ch = (unsigned char)*c->p++;
        if (ch == '"') break;
        if (ch < 0x20) return fail(c, "control character in string");
        char tmp[4];
        size_t k = 1;
        tmp[0] = (char)ch;
        if (ch == '\\') {
            if (c->p >= c->end) return fail(c, "unterminated string");
            char e = *c->p++;
            switch (e) {
            case '"': case '\\': case '/': tmp[0] = e; break;
            case 'b': tmp[0] = '\b'; break;
            case 'f': tmp[0] = '\f'; break;
            case 'n': tmp[0] = '\n'; break;
            case 'r': tmp[0] = '\r'; break;
            case 't': tmp[0] = '\t'; break;
            case 'u': {
                uint32_t cp, lo;
                if (!hex4(c, &cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    // A high surrogate must be followed by \uDC00..\uDFFF.
                    if (c->end - c->p < 2 || c->p[0] != '\\' || c->p[1] != 'u') return fail(c, "bad \\u escape");
                    c->p += 2;
                    if (!hex4(c, &lo)) return false;
                    if (lo < 0xDC00 || lo > 0xDFFF) return fail(c, "bad \\u escape");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return fail(c, "bad \\u escape");
                }
                if (cp == 0) return fail(c, "NUL in string");
                k = utf8_put(cp, tmp);
                break;
            }
            default:
                return fail(c, "bad escape");
            }
        }
        if (full || n + k + 1 > cap) {
            if (!truncate) return fail(c, "text too long");
            full = true;
            continue;
        }
        memcpy(dst + n, tmp, k);
        n += k;
    }
    dst[n] = '\0';
    if (out_len) *out_len = n;
    return true;
}

static bool is_null(cur_t *c) {
    return peek(c) == 'n';
}

// A string value copied into the trip's pool. null and "" leave *out at 0.
static bool pool_string(cur_t *c, travel_str_t *out) {
    if (is_null(c)) return literal(c, "null");
    travel_trip_t *t = c->t;
    size_t cap = TRAVEL_POOL_SIZE - t->pool_used;
    size_t len = 0;
    if (cap < 2) return fail(c, "trip text exceeds the device limit");
    if (peek(c) != '"') return fail(c, "expected a string");
    if (!read_string(c, t->pool + t->pool_used, cap, false, &len)) {
        if (c->err && c->err->msg && strcmp(c->err->msg, "text too long") == 0) {
            c->err->msg = "trip text exceeds the device limit";
        }
        return false;
    }
    if (len == 0) return true;
    *out = t->pool_used;
    t->pool_used = (uint16_t)(t->pool_used + len + 1);
    return true;
}

// A short string value (dates, times, enum names). *present is false for null.
static bool small_string(cur_t *c, char *buf, size_t cap, bool *present) {
    *present = false;
    if (is_null(c)) return literal(c, "null");
    if (peek(c) != '"') return fail(c, "expected a string");
    if (!read_string(c, buf, cap, true, NULL)) return false;
    *present = true;
    return true;
}

static bool number(cur_t *c, double *out, bool *present) {
    *present = false;
    if (is_null(c)) return literal(c, "null");
    char buf[32];
    size_t n = 0;
    peek(c);
    // (strchr would also match the terminator, so NUL is excluded first.)
    while (c->p < c->end && n < sizeof(buf) - 1 && *c->p && strchr("+-0123456789.eE", *c->p)) buf[n++] = *c->p++;
    buf[n] = '\0';
    char *stop = NULL;
    double v = strtod(buf, &stop);
    if (n == 0 || !stop || *stop != '\0') return fail(c, "expected a number");
    *out = v;
    *present = true;
    return true;
}

static bool skip_value(cur_t *c);

// Steps to the next object member and reads its key. *more is false at '}'.
static bool obj_next(cur_t *c, bool *first, char *key, size_t cap, bool *more) {
    if (peek(c) == '}') {
        c->p++;
        *more = false;
        return true;
    }
    if (!*first && !expect(c, ',')) return false;
    *first = false;
    if (peek(c) != '"') return fail(c, "malformed JSON");
    if (!read_string(c, key, cap, true, NULL) || !expect(c, ':')) return false;
    *more = true;
    return true;
}

// Steps to the next array element. *more is false at ']'.
static bool arr_next(cur_t *c, bool *first, bool *more) {
    if (peek(c) == ']') {
        c->p++;
        *more = false;
        return true;
    }
    if (!*first && !expect(c, ',')) return false;
    *first = false;
    *more = true;
    return true;
}

static bool skip_value(cur_t *c) {
    char scratch[32];
    bool first = true, more = true, present;
    double d;
    int ch = peek(c);
    if (ch == '"') return read_string(c, scratch, sizeof(scratch), true, NULL);
    if (ch == 't') return literal(c, "true");
    if (ch == 'f') return literal(c, "false");
    if (ch == 'n') return literal(c, "null");
    if (ch != '{' && ch != '[') return number(c, &d, &present);

    if (++c->depth > MAX_DEPTH) return fail(c, "JSON nested too deeply");
    c->p++;
    if (ch == '{') {
        for (;;) {
            if (!obj_next(c, &first, scratch, sizeof(scratch), &more)) return false;
            if (!more) break;
            if (!skip_value(c)) return false;
        }
    } else {
        for (;;) {
            if (!arr_next(c, &first, &more)) return false;
            if (!more) break;
            if (!skip_value(c)) return false;
        }
    }
    c->depth--;
    return true;
}

// ---------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------

static const char *const TYPE_NAMES[TRAVEL_TYPE_COUNT] = {
    "other", "transport", "hotel", "sightseeing", "food", "shopping",
    "flight", "train", "bus", "walking", "event", "free_time",
};

static const char *const STATUS_NAMES[] = {
    "upcoming", "active", "completed", "missed", "cancelled", "changed",
};

const char *travel_type_name(travel_type_t type) {
    return (unsigned)type < TRAVEL_TYPE_COUNT ? TYPE_NAMES[type] : "other";
}

const char *travel_status_name(travel_status_t status) {
    return (unsigned)status <= TRAVEL_ST_CHANGED ? STATUS_NAMES[status] : "upcoming";
}

// ---------------------------------------------------------------------------
// trip / days / activities
// ---------------------------------------------------------------------------

static bool date_value(cur_t *c, int32_t *out, bool *present) {
    char buf[16];
    if (!small_string(c, buf, sizeof(buf), present)) return false;
    if (*present && !travel_parse_date(buf, out)) return fail(c, "invalid date (expected YYYY-MM-DD)");
    return true;
}

static bool offset_value(cur_t *c, int16_t *out, bool *present) {
    double v;
    if (!number(c, &v, present)) return false;
    if (!*present) return true;
    if (v < -720 || v > 840 || v != (double)(int)v) return fail(c, "utc_offset_minutes out of range");
    *out = (int16_t)v;
    return true;
}

static bool parse_trip(cur_t *c) {
    travel_trip_t *t = c->t;
    char key[32];
    bool first = true, more, present;
    if (!expect(c, '{')) return false;
    for (;;) {
        if (!obj_next(c, &first, key, sizeof(key), &more)) return false;
        if (!more) return true;
        bool ok;
        if (strcmp(key, "id") == 0) ok = pool_string(c, &t->id);
        else if (strcmp(key, "name") == 0) ok = pool_string(c, &t->name);
        else if (strcmp(key, "timezone") == 0) ok = pool_string(c, &t->timezone);
        else if (strcmp(key, "home_currency") == 0) ok = pool_string(c, &t->home_currency);
        else if (strcmp(key, "destination_currency") == 0) ok = pool_string(c, &t->destination_currency);
        else if (strcmp(key, "start_date") == 0) ok = date_value(c, &t->start_date, &present);
        else if (strcmp(key, "end_date") == 0) ok = date_value(c, &t->end_date, &present);
        else if (strcmp(key, "utc_offset_minutes") == 0) {
            ok = offset_value(c, &t->utc_offset_min, &present);
            if (ok && present) c->have_offset = true;
        } else ok = skip_value(c);
        if (!ok) return false;
    }
}

// One activity time, relative to the day's date.
static bool time_value(cur_t *c, int32_t day_date, int16_t *out, bool *plain) {
    char buf[24];
    bool present;
    int32_t minutes;
    if (!small_string(c, buf, sizeof(buf), &present)) return false;
    if (!present || buf[0] == '\0') return true;
    if (!travel_parse_time(buf, day_date, &minutes, plain)) {
        return fail(c, "invalid time (expected HH:MM or YYYY-MM-DDTHH:MM)");
    }
    *out = (int16_t)minutes;
    return true;
}

static bool parse_activity(cur_t *c, int day_index, int32_t day_date) {
    travel_trip_t *t = c->t;
    if (t->act_count >= TRAVEL_MAX_ACTS) return fail(c, "too many activities for this device");
    travel_activity_t *a = &t->acts[t->act_count];
    memset(a, 0, sizeof(*a));
    a->start_min = a->end_min = a->leave_by_min = a->departure_min = a->arrival_min = TRAVEL_NO_MIN;
    a->status = TRAVEL_ST_AUTO;
    a->day = (uint8_t)day_index;

    char key[32], word[16];
    bool first = true, more, present;
    bool end_plain = false, leave_plain = false, arrive_plain = false, unused = false;
    bool have_lat = false, have_lon = false;
    double lat = 0, lon = 0;
    if (!expect(c, '{')) return false;
    for (;;) {
        if (!obj_next(c, &first, key, sizeof(key), &more)) return false;
        if (!more) break;
        bool ok;
        if (strcmp(key, "id") == 0) ok = pool_string(c, &a->id);
        else if (strcmp(key, "title") == 0) ok = pool_string(c, &a->title);
        else if (strcmp(key, "location_name") == 0) ok = pool_string(c, &a->location_name);
        else if (strcmp(key, "address") == 0) ok = pool_string(c, &a->address);
        else if (strcmp(key, "city") == 0) ok = pool_string(c, &a->city);
        else if (strcmp(key, "notes") == 0) ok = pool_string(c, &a->notes);
        else if (strcmp(key, "booking_reference") == 0) ok = pool_string(c, &a->booking_reference);
        else if (strcmp(key, "transport_type") == 0) ok = pool_string(c, &a->transport_type);
        else if (strcmp(key, "operator") == 0) ok = pool_string(c, &a->operator_name);
        else if (strcmp(key, "service_name") == 0) ok = pool_string(c, &a->service_name);
        else if (strcmp(key, "service_number") == 0) ok = pool_string(c, &a->service_number);
        else if (strcmp(key, "origin") == 0) ok = pool_string(c, &a->origin);
        else if (strcmp(key, "destination") == 0) ok = pool_string(c, &a->destination);
        else if (strcmp(key, "platform") == 0) ok = pool_string(c, &a->platform);
        else if (strcmp(key, "reservation_reference") == 0) ok = pool_string(c, &a->reservation_reference);
        else if (strcmp(key, "start_time") == 0) ok = time_value(c, day_date, &a->start_min, &unused);
        else if (strcmp(key, "end_time") == 0) ok = time_value(c, day_date, &a->end_min, &end_plain);
        else if (strcmp(key, "leave_by") == 0) ok = time_value(c, day_date, &a->leave_by_min, &leave_plain);
        else if (strcmp(key, "departure_time") == 0 || strcmp(key, "scheduled_departure") == 0) {
            ok = time_value(c, day_date, &a->departure_min, &unused);
        } else if (strcmp(key, "scheduled_arrival") == 0) ok = time_value(c, day_date, &a->arrival_min, &arrive_plain);
        else if (strcmp(key, "latitude") == 0) ok = number(c, &lat, &have_lat);
        else if (strcmp(key, "longitude") == 0) ok = number(c, &lon, &have_lon);
        else if (strcmp(key, "type") == 0) {
            ok = small_string(c, word, sizeof(word), &present);
            // An unknown type from a newer companion is shown as "other".
            for (int i = 0; ok && present && i < TRAVEL_TYPE_COUNT; i++) {
                if (strcmp(word, TYPE_NAMES[i]) == 0) a->type = (uint8_t)i;
            }
        } else if (strcmp(key, "status") == 0) {
            ok = small_string(c, word, sizeof(word), &present);
            // "upcoming" and "active" are always calculated from the clock.
            for (int i = TRAVEL_ST_COMPLETED; ok && present && i <= TRAVEL_ST_CHANGED; i++) {
                if (strcmp(word, STATUS_NAMES[i]) == 0) a->status = (uint8_t)i;
            }
        } else ok = skip_value(c);
        if (!ok) return false;
    }

    // "23:40" to "00:25" arrives after midnight.
    if (a->arrival_min != TRAVEL_NO_MIN && a->departure_min != TRAVEL_NO_MIN &&
        a->arrival_min < a->departure_min && arrive_plain) {
        a->arrival_min += 1440;
    }
    // A transport record may give only its scheduled times.
    if (a->start_min == TRAVEL_NO_MIN) a->start_min = a->departure_min;
    if (a->end_min == TRAVEL_NO_MIN) a->end_min = a->arrival_min;
    if (a->start_min != TRAVEL_NO_MIN) {
        // "23:30" to "00:45" spans midnight; "22:00" for a "00:30" start is the evening before.
        if (a->end_min != TRAVEL_NO_MIN && a->end_min < a->start_min && end_plain) a->end_min += 1440;
        if (a->leave_by_min != TRAVEL_NO_MIN && a->leave_by_min > a->start_min && leave_plain) a->leave_by_min -= 1440;
        if (a->end_min != TRAVEL_NO_MIN && a->end_min < a->start_min) return fail(c, "activity ends before it starts");
        if (a->leave_by_min != TRAVEL_NO_MIN && a->leave_by_min > a->start_min) {
            return fail(c, "leave_by is after the start time");
        }
    } else {
        a->end_min = a->leave_by_min = TRAVEL_NO_MIN;   // unscheduled: no clock times at all
    }
    if (have_lat && have_lon) {
        if (lat < -90 || lat > 90 || lon < -180 || lon > 180) return fail(c, "coordinates out of range");
        a->lat_e5 = (int32_t)(lat * 100000.0 + (lat < 0 ? -0.5 : 0.5));
        a->lon_e5 = (int32_t)(lon * 100000.0 + (lon < 0 ? -0.5 : 0.5));
        a->flags |= TRAVEL_ACT_HAS_COORDS;
    }
    if (!a->title && !a->location_name && a->type == TRAVEL_TYPE_OTHER) {
        return fail(c, "activity needs a title, location_name, or type");
    }
    t->act_count++;
    return true;
}

// "locations": ["Sapporo", "Toyako"] -> "Sapporo > Toyako" in the pool.
static bool parse_locations(cur_t *c, travel_str_t *route) {
    travel_trip_t *t = c->t;
    bool first = true, more, present;
    char name[40];
    uint16_t start = t->pool_used;
    size_t n = 0;
    if (is_null(c)) return literal(c, "null");
    if (!expect(c, '[')) return false;
    for (;;) {
        if (!arr_next(c, &first, &more)) return false;
        if (!more) break;
        if (!small_string(c, name, sizeof(name), &present)) return false;
        if (!present || name[0] == '\0') continue;
        size_t need = strlen(name) + (n ? 3 : 0) + 1;
        if ((size_t)start + n + need > TRAVEL_POOL_SIZE) return fail(c, "trip text exceeds the device limit");
        if (n) {
            memcpy(t->pool + start + n, " > ", 3);
            n += 3;
        }
        memcpy(t->pool + start + n, name, strlen(name) + 1);
        n += strlen(name);
    }
    if (n) {
        *route = start;
        t->pool_used = (uint16_t)(start + n + 1);
    }
    return true;
}

// Finds "date" in the day object at the cursor without consuming it, because
// activity times are relative to it and it may come after "activities".
static bool peek_day_date(cur_t *c, int32_t *date) {
    const char *save = c->p;
    int depth = c->depth;
    char key[32];
    bool first = true, more, present = false, found = false;
    if (!expect(c, '{')) return false;
    for (;;) {
        if (!obj_next(c, &first, key, sizeof(key), &more)) return false;
        if (!more) break;
        if (strcmp(key, "date") == 0) {
            if (!date_value(c, date, &present)) return false;
            found = found || present;
        } else if (!skip_value(c)) {
            return false;
        }
    }
    c->p = save;
    c->depth = depth;
    return found ? true : fail(c, "day without a date");
}

static bool parse_day(cur_t *c) {
    travel_trip_t *t = c->t;
    if (t->day_count >= TRAVEL_MAX_DAYS) return fail(c, "too many days for this device");
    int index = t->day_count;
    travel_day_t *d = &t->days[index];
    memset(d, 0, sizeof(*d));
    d->utc_offset_min = NO_OFFSET;
    d->first = t->act_count;
    if (!peek_day_date(c, &d->date)) return false;
    for (int i = 0; i < index; i++) {
        if (t->days[i].date == d->date) return fail(c, "two days have the same date");
    }

    char key[32];
    bool first = true, more, present, afirst, amore;
    if (!expect(c, '{')) return false;
    for (;;) {
        if (!obj_next(c, &first, key, sizeof(key), &more)) return false;
        if (!more) break;
        bool ok = true;
        if (strcmp(key, "primary_location") == 0) ok = pool_string(c, &d->primary_location);
        else if (strcmp(key, "locations") == 0) ok = parse_locations(c, &d->route);
        else if (strcmp(key, "utc_offset_minutes") == 0) ok = offset_value(c, &d->utc_offset_min, &present);
        else if (strcmp(key, "activities") == 0 && !is_null(c)) {
            if (d->count) return fail(c, "day has two activity lists");
            if (!expect(c, '[')) return false;
            afirst = true;
            for (;;) {
                if (!arr_next(c, &afirst, &amore)) return false;
                if (!amore) break;
                if (!parse_activity(c, index, d->date)) return false;
            }
            d->count = (uint8_t)(t->act_count - d->first);
        } else ok = skip_value(c);
        if (!ok) return false;
    }
    t->day_count++;
    return true;
}

static int16_t sort_key(const travel_activity_t *a) {
    return a->start_min == TRAVEL_NO_MIN ? INT16_MAX : a->start_min;   // unscheduled last
}

// Sorts days by date and each day's activities by start time (both stable).
static void sort_trip(travel_trip_t *t) {
    for (int d = 0; d < t->day_count; d++) {
        travel_activity_t *a = &t->acts[t->days[d].first];
        for (int i = 1; i < t->days[d].count; i++) {
            travel_activity_t moving = a[i];
            int j = i;
            while (j > 0 && sort_key(&a[j - 1]) > sort_key(&moving)) {
                a[j] = a[j - 1];
                j--;
            }
            a[j] = moving;
        }
    }
    for (int i = 1; i < t->day_count; i++) {
        travel_day_t moving = t->days[i];
        int j = i;
        while (j > 0 && t->days[j - 1].date > moving.date) {
            t->days[j] = t->days[j - 1];
            j--;
        }
        t->days[j] = moving;
    }
    for (int d = 0; d < t->day_count; d++) {
        for (int i = 0; i < t->days[d].count; i++) t->acts[t->days[d].first + i].day = (uint8_t)d;
    }
}

static bool finish(cur_t *c, bool have_version, double version, bool have_trip, bool have_days) {
    travel_trip_t *t = c->t;
    if (!have_version) return fail(c, "schema_version is missing");
    if (version != (double)TRAVEL_SCHEMA_VERSION) return fail(c, "unsupported schema_version");
    if (!have_trip) return fail(c, "trip is missing");
    if (!have_days) return fail(c, "days is missing");
    if (!t->id || !t->name) return fail(c, "trip needs an id and a name");
    if (!t->start_date || !t->end_date) return fail(c, "trip needs start_date and end_date");
    if (t->end_date < t->start_date) return fail(c, "trip ends before it starts");
    if (!c->have_offset && !travel_tz_offset(travel_str(t, t->timezone), &t->utc_offset_min)) {
        return fail(c, "trip needs utc_offset_minutes for this timezone");
    }
    for (int d = 0; d < t->day_count; d++) {
        if (t->days[d].utc_offset_min == NO_OFFSET) t->days[d].utc_offset_min = t->utc_offset_min;
    }
    sort_trip(t);
    t->schema_version = TRAVEL_SCHEMA_VERSION;
    t->loaded = true;
    return true;
}

bool travel_json_parse(const char *json, size_t len, travel_trip_t *out, travel_err_t *err) {
    if (err) {
        err->msg = NULL;
        err->offset = 0;
    }
    memset(out, 0, sizeof(*out));
    out->pool_used = 1;   // pool[0] is the shared empty string
    cur_t c = { .p = json, .end = json + (json ? len : 0), .base = json, .t = out, .err = err };

    char key[32];
    bool first = true, more, ok = json != NULL && len <= TRAVEL_JSON_MAX;
    bool have_version = false, have_trip = false, have_days = false, dfirst, dmore;
    double version = 0;
    if (!ok) fail(&c, json ? "trip data is too large" : "no trip data");
    ok = ok && expect(&c, '{');
    while (ok) {
        ok = obj_next(&c, &first, key, sizeof(key), &more);
        if (!ok || !more) break;
        if (strcmp(key, "schema_version") == 0) {
            ok = number(&c, &version, &have_version);
        } else if (strcmp(key, "trip") == 0 && !have_trip) {
            have_trip = true;
            ok = parse_trip(&c);
        } else if (strcmp(key, "days") == 0 && !have_days) {
            have_days = true;
            ok = expect(&c, '[');
            dfirst = true;
            while (ok) {
                ok = arr_next(&c, &dfirst, &dmore);
                if (!ok || !dmore) break;
                ok = parse_day(&c);
            }
        } else {
            ok = skip_value(&c);
        }
    }
    if (ok && peek(&c) != -1) ok = fail(&c, "unexpected data after the trip");
    ok = ok && finish(&c, have_version, version, have_trip, have_days);
    if (!ok) memset(out, 0, sizeof(*out));
    return ok;
}
