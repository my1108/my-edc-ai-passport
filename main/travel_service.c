// main/travel_service.c - see travel_service.h.
#include "travel_service.h"

#include <string.h>

#include "travel_time.h"

// An activity without end_time counts as running for this long, unless the
// next activity starts sooner.
#define IMPLIED_DURATION_MIN 60
#define IMPLIED_HOTEL_MIN    15

static bool valid_act(const travel_trip_t *t, int act) {
    return t && t->loaded && act >= 0 && act < t->act_count;
}

// UTC minute of 00:00 local on the activity's day.
static int32_t day_base(const travel_trip_t *t, const travel_activity_t *a) {
    const travel_day_t *d = &t->days[a->day];
    return d->date * 1440 - d->utc_offset_min;
}

static int32_t abs_time(const travel_trip_t *t, int act, int16_t minutes) {
    if (!valid_act(t, act) || minutes == TRAVEL_NO_MIN) return TRAVEL_T_NONE;
    return day_base(t, &t->acts[act]) + minutes;
}

int32_t travel_act_start(const travel_trip_t *t, int act) {
    return valid_act(t, act) ? abs_time(t, act, t->acts[act].start_min) : TRAVEL_T_NONE;
}

int32_t travel_act_leave_by(const travel_trip_t *t, int act) {
    return valid_act(t, act) ? abs_time(t, act, t->acts[act].leave_by_min) : TRAVEL_T_NONE;
}

static bool record_dropped(const travel_activity_t *a) {
    return a->status == TRAVEL_ST_CANCELLED || a->status == TRAVEL_ST_MISSED;
}

int32_t travel_act_end(const travel_trip_t *t, int act) {
    int32_t start = travel_act_start(t, act);
    if (start == TRAVEL_T_NONE) return TRAVEL_T_NONE;
    if (t->acts[act].end_min != TRAVEL_NO_MIN) return abs_time(t, act, t->acts[act].end_min);
    // A check-in or check-out is a moment, not an hour: it must not hide the
    // train that follows it.
    int32_t end = start + (t->acts[act].type == TRAVEL_TYPE_HOTEL ? IMPLIED_HOTEL_MIN : IMPLIED_DURATION_MIN);
    for (int i = 0; i < t->act_count; i++) {
        if (i == act || record_dropped(&t->acts[i])) continue;
        int32_t other = travel_act_start(t, i);
        if (other != TRAVEL_T_NONE && other > start && other < end) end = other;
    }
    return end;
}

bool travel_act_is_changed(const travel_trip_t *t, int act) {
    return valid_act(t, act) && t->acts[act].status == TRAVEL_ST_CHANGED;
}

travel_status_t travel_act_status(const travel_ctx_t *c, int act) {
    const travel_trip_t *t = c->trip;
    if (!valid_act(t, act)) return TRAVEL_ST_UPCOMING;
    const travel_activity_t *a = &t->acts[act];
    if (record_dropped(a)) return (travel_status_t)a->status;
    if (a->status == TRAVEL_ST_COMPLETED || travel_mark_get(c->marks, act)) return TRAVEL_ST_COMPLETED;
    travel_status_t ahead = a->status == TRAVEL_ST_CHANGED ? TRAVEL_ST_CHANGED : TRAVEL_ST_UPCOMING;
    if (!c->now_valid) return ahead;
    int32_t start = travel_act_start(t, act);
    if (start == TRAVEL_T_NONE) {
        // Unscheduled: it is over once its day is over.
        return c->now >= day_base(t, a) + 1440 ? TRAVEL_ST_COMPLETED : ahead;
    }
    if (c->now < start) return ahead;
    return c->now < travel_act_end(t, act) ? TRAVEL_ST_ACTIVE : TRAVEL_ST_COMPLETED;
}

// Still part of the plan: not cancelled, missed, or finished by data or by hand.
static bool is_live(const travel_ctx_t *c, int act) {
    const travel_activity_t *a = &c->trip->acts[act];
    return !record_dropped(a) && a->status != TRAVEL_ST_COMPLETED && !travel_mark_get(c->marks, act);
}

int travel_current_activity(const travel_ctx_t *c) {
    const travel_trip_t *t = c->trip;
    if (!t || !t->loaded || !c->now_valid) return -1;
    int best = -1;
    int32_t best_start = 0, best_end = 0;
    bool best_free = false;
    for (int i = 0; i < t->act_count; i++) {
        if (!is_live(c, i)) continue;
        int32_t start = travel_act_start(t, i);
        if (start == TRAVEL_T_NONE || c->now < start) continue;
        int32_t end = travel_act_end(t, i);
        if (c->now >= end) continue;
        bool is_free = t->acts[i].type == TRAVEL_TYPE_FREE_TIME;
        bool better = best < 0 || (best_free && !is_free) ||
                      (best_free == is_free && (start > best_start || (start == best_start && end < best_end)));
        if (better) {
            best = i;
            best_start = start;
            best_end = end;
            best_free = is_free;
        }
    }
    return best;
}

int travel_next_activity(const travel_ctx_t *c) {
    const travel_trip_t *t = c->trip;
    if (!t || !t->loaded || !c->now_valid) return -1;
    int best = -1;
    int32_t best_start = 0;
    for (int i = 0; i < t->act_count; i++) {
        if (!is_live(c, i) || t->acts[i].type == TRAVEL_TYPE_FREE_TIME) continue;
        int32_t start = travel_act_start(t, i);
        if (start == TRAVEL_T_NONE || start <= c->now) continue;
        if (best < 0 || start < best_start) {
            best = i;
            best_start = start;
        }
    }
    return best;
}

int travel_previous_activity(const travel_ctx_t *c) {
    const travel_trip_t *t = c->trip;
    if (!t || !t->loaded || !c->now_valid) return -1;
    int best = -1;
    int32_t best_end = 0;
    for (int i = 0; i < t->act_count; i++) {
        if (t->acts[i].status == TRAVEL_ST_CANCELLED) continue;
        int32_t end = travel_act_end(t, i);
        if (end == TRAVEL_T_NONE || end > c->now) continue;
        if (best < 0 || end >= best_end) {
            best = i;
            best_end = end;
        }
    }
    return best;
}

int travel_following_activity(const travel_ctx_t *c, int act) {
    const travel_trip_t *t = c->trip;
    if (!valid_act(t, act)) return -1;
    const travel_day_t *d = &t->days[t->acts[act].day];
    for (int i = act + 1; i < d->first + d->count; i++) {
        if (is_live(c, i) && t->acts[i].type != TRAVEL_TYPE_FREE_TIME &&
            t->acts[i].start_min != TRAVEL_NO_MIN) {
            return i;
        }
    }
    return -1;
}

int32_t travel_time_until_activity(const travel_ctx_t *c, int act) {
    int32_t start = travel_act_start(c->trip, act);
    return start == TRAVEL_T_NONE || !c->now_valid ? TRAVEL_T_NONE : start - c->now;
}

int32_t travel_time_until_departure(const travel_ctx_t *c, int act) {
    int32_t leave = travel_act_leave_by(c->trip, act);
    return leave == TRAVEL_T_NONE || !c->now_valid ? TRAVEL_T_NONE : leave - c->now;
}

int travel_day_for_date(const travel_trip_t *t, int32_t date) {
    if (!t || !t->loaded) return -1;
    for (int d = 0; d < t->day_count; d++) {
        if (t->days[d].date == date) return d;
    }
    return -1;
}

static int day_containing(const travel_trip_t *t, int32_t now) {
    for (int d = 0; d < t->day_count; d++) {
        int32_t base = t->days[d].date * 1440 - t->days[d].utc_offset_min;
        if (now >= base && now < base + 1440) return d;
    }
    return -1;
}

int travel_today(const travel_ctx_t *c) {
    if (!c->trip || !c->trip->loaded || !c->now_valid) return -1;
    return day_containing(c->trip, c->now);
}

void travel_local_time(const travel_trip_t *t, int32_t now, int32_t *date, int32_t *minute_of_day) {
    int32_t offset = 0;
    if (t && t->loaded) {
        int d = day_containing(t, now);
        offset = d >= 0 ? t->days[d].utc_offset_min : t->utc_offset_min;
    }
    if (date) *date = travel_floor_div(now + offset, 1440);
    if (minute_of_day) *minute_of_day = travel_floor_mod(now + offset, 1440);
}

int travel_next_day_with_activities(const travel_trip_t *t, int32_t after_date) {
    if (!t || !t->loaded) return -1;
    for (int d = 0; d < t->day_count; d++) {   // days are sorted by date
        if (t->days[d].date > after_date && t->days[d].count > 0) return d;
    }
    return -1;
}

static bool has_reference(const travel_activity_t *a) {
    return a->booking_reference || a->reservation_reference;
}

int travel_saved_count(const travel_trip_t *t) {
    int n = 0;
    if (!t || !t->loaded) return 0;
    for (int i = 0; i < t->act_count; i++) n += has_reference(&t->acts[i]);
    return n;
}

int travel_saved_at(const travel_trip_t *t, int n) {
    if (!t || !t->loaded || n < 0) return -1;
    for (int i = 0; i < t->act_count; i++) {
        if (has_reference(&t->acts[i]) && n-- == 0) return i;
    }
    return -1;
}

travel_now_t travel_now(const travel_ctx_t *c) {
    const travel_trip_t *t = c->trip;
    travel_now_t n;
    memset(&n, 0, sizeof(n));
    n.today = n.act = n.then = n.next_day = -1;
    n.leave_in = TRAVEL_T_NONE;
    if (!t || !t->loaded) {
        n.state = TRAVEL_NOW_NO_TRIP;
        return n;
    }
    if (!c->now_valid) {
        n.state = TRAVEL_NOW_NO_CLOCK;
        return n;
    }

    int32_t local_date;
    travel_local_time(t, c->now, &local_date, NULL);
    n.today = travel_today(c);
    if (n.today >= 0) {
        const travel_day_t *d = &t->days[n.today];
        for (int i = d->first; i < d->first + d->count; i++) {
            travel_status_t st = travel_act_status(c, i);
            if (st == TRAVEL_ST_CANCELLED) continue;
            n.total_today++;
            if (st == TRAVEL_ST_COMPLETED) n.done_today++;
        }
    }

    int cur = travel_current_activity(c);
    int next = travel_next_activity(c);
    // "Today's" next activity also covers one listed under an earlier day that
    // runs past midnight (a 00:30 bus on yesterday's list).
    bool next_is_today = next >= 0 && t->days[t->acts[next].day].date <= local_date;

    if (cur >= 0) {
        n.state = TRAVEL_NOW_ACTIVE;
        n.act = cur;
        n.minutes = travel_act_end(t, cur) - c->now;
        n.then = next_is_today ? next : -1;
        return n;
    }
    if (next < 0) {
        n.state = TRAVEL_NOW_TRIP_DONE;
        return n;
    }
    n.act = next;
    n.minutes = travel_act_start(t, next) - c->now;
    if (next_is_today) {
        // Between two activities once anything on that day has already begun.
        const travel_day_t *d = &t->days[t->acts[next].day];
        bool begun = false;
        for (int i = d->first; i < d->first + d->count; i++) {
            int32_t start = travel_act_start(t, i);
            if (t->acts[i].status != TRAVEL_ST_CANCELLED && start != TRAVEL_T_NONE && start <= c->now) begun = true;
        }
        n.state = begun ? TRAVEL_NOW_BETWEEN : TRAVEL_NOW_NEXT;
        n.then = travel_following_activity(c, next);
        n.leave_in = travel_time_until_departure(c, next);
        return n;
    }
    n.next_day = t->acts[next].day;
    n.days_until = t->days[n.next_day].date - local_date;
    if (n.total_today > 0) {
        n.state = TRAVEL_NOW_DAY_DONE;
    } else if (travel_previous_activity(c) < 0) {
        n.state = TRAVEL_NOW_BEFORE_TRIP;
    } else {
        n.state = TRAVEL_NOW_REST_DAY;
    }
    return n;
}
