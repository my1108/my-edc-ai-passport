// main/travel_service.h - the itinerary engine: activity status, "what am I
// doing now / next", day lookups, and the Now-screen decision.
//
// Pure C over travel_trip_t (host tests: tests/test_travel.c). Every function
// takes the current instant as an argument (`now`, UTC minutes since 1970), so
// the engine has no clock of its own and can be tested at any moment of the
// trip. Activities are addressed by index into trip->acts; -1 means "none".
//
// Future modules plug in beside this one, not inside it:
//   - weather reads an activity's latitude/longitude/city and start time;
//   - live transport status keeps its own table keyed by activity index and is
//     drawn next to the scheduled time, never written into the record;
//   - status pushed by the phone arrives as a new trip.json (record status) or,
//     later, as an overlay like travel_marks_t below.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "travel_model.h"

// The user's "done" marks. Kept apart from the itinerary records so the
// scheduled data stays exactly as it was synced.
typedef struct {
    uint8_t done[(TRAVEL_MAX_ACTS + 7) / 8];
} travel_marks_t;

static inline bool travel_mark_get(const travel_marks_t *m, int act) {
    return m && act >= 0 && act < TRAVEL_MAX_ACTS && (m->done[act / 8] >> (act % 8)) & 1;
}

static inline void travel_mark_set(travel_marks_t *m, int act, bool done) {
    if (!m || act < 0 || act >= TRAVEL_MAX_ACTS) return;
    if (done) m->done[act / 8] |= (uint8_t)(1u << (act % 8));
    else m->done[act / 8] &= (uint8_t)~(1u << (act % 8));
}

// Everything the engine needs to answer a question.
typedef struct {
    const travel_trip_t *trip;
    const travel_marks_t *marks;   // may be NULL
    int32_t now;                   // UTC minutes since 1970
    bool now_valid;                // false until the device clock has been set
} travel_ctx_t;

// --- Absolute times (UTC minutes), TRAVEL_T_NONE when the record has none ---

int32_t travel_act_start(const travel_trip_t *t, int act);
// The given end time, or an implied one for an activity without end_time:
// one hour after the start, cut short by the next activity's start.
int32_t travel_act_end(const travel_trip_t *t, int act);
int32_t travel_act_leave_by(const travel_trip_t *t, int act);

// --- Status ---

// cancelled / missed come from the data; completed from the data, the user's
// mark, or the clock; active / upcoming from the clock; changed is reported
// while a changed activity is still ahead. Without a valid clock everything not
// explicitly finished is upcoming.
travel_status_t travel_act_status(const travel_ctx_t *c, int act);
// True when the record carries status "changed", whatever the clock says.
bool travel_act_is_changed(const travel_trip_t *t, int act);

// --- Lookups ---

// The activity in progress. With overlaps, the one that started last wins
// (then the one ending first); a free_time block only when nothing else runs.
int travel_current_activity(const travel_ctx_t *c);
// The next activity still to start, anywhere in the trip. Skips cancelled,
// missed, finished, and free_time entries.
int travel_next_activity(const travel_ctx_t *c);
// The activity that ended most recently.
int travel_previous_activity(const travel_ctx_t *c);
// The next activity after `act` on the same day, for the "Then:" line.
int travel_following_activity(const travel_ctx_t *c, int act);

// Minutes until the start / until leave_by. Negative once passed;
// TRAVEL_T_NONE when the record has no such time.
int32_t travel_time_until_activity(const travel_ctx_t *c, int act);
int32_t travel_time_until_departure(const travel_ctx_t *c, int act);

// Day index for a civil date, or -1.
int travel_day_for_date(const travel_trip_t *t, int32_t date);
// Local date and minute of day at `now`, using the offset of the trip day that
// contains it (or the trip's default offset outside every listed day).
void travel_local_time(const travel_trip_t *t, int32_t now, int32_t *date, int32_t *minute_of_day);
// The trip day that contains `now`, or -1 (before/after the trip, or a date
// the trip does not list).
int travel_today(const travel_ctx_t *c);
// First day after `after_date` that has at least one activity, or -1.
int travel_next_day_with_activities(const travel_trip_t *t, int32_t after_date);

// Activities with a booking or reservation reference ("Saved Info").
int travel_saved_count(const travel_trip_t *t);
int travel_saved_at(const travel_trip_t *t, int n);   // n-th such activity, or -1

// --- The Now screen ---

typedef enum {
    TRAVEL_NOW_NO_TRIP = 0,   // nothing loaded
    TRAVEL_NOW_NO_CLOCK,      // trip loaded, clock never set
    TRAVEL_NOW_ACTIVE,        // an activity is in progress ("NOW")
    TRAVEL_NOW_NEXT,          // before today's next activity, nothing done yet ("NEXT")
    TRAVEL_NOW_BETWEEN,       // between two of today's activities ("NEXT" + free time)
    TRAVEL_NOW_DAY_DONE,      // today's activities are over; the next one is on a later day
    TRAVEL_NOW_REST_DAY,      // nothing planned today; the next one is on a later day
    TRAVEL_NOW_BEFORE_TRIP,   // the trip has not started
    TRAVEL_NOW_TRIP_DONE,     // nothing left
} travel_now_state_t;

typedef struct {
    travel_now_state_t state;
    int today;            // day index containing `now`, or -1
    int act;              // ACTIVE: current. NEXT/BETWEEN: next. Later-day states: first activity ahead.
    int then;             // the activity after `act` on its day, or -1
    int32_t minutes;      // ACTIVE: until it ends. Otherwise: until `act` starts.
    int32_t leave_in;     // minutes until leave_by of `act` (negative: overdue), or TRAVEL_T_NONE
    int next_day;         // later-day states: the day index of `act`, or -1
    int32_t days_until;   // later-day states: whole local days until next_day
    int done_today;       // activities of today that are completed
    int total_today;      // activities of today, not counting cancelled ones
} travel_now_t;

travel_now_t travel_now(const travel_ctx_t *c);
