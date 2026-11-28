// main/travel_json.h - trip.json -> travel_trip_t, with validation.
//
// One pass, no heap, no JSON tree: strings are decoded straight into the
// trip's string pool. Unknown keys are skipped, so a newer companion can add
// fields without breaking this firmware; a newer schema_version is refused.
// Pure C (host tests: tests/test_travel.c).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "travel_model.h"

typedef struct {
    const char *msg;     // static text, NULL when there is no error
    size_t offset;       // byte offset in the JSON where parsing stopped
} travel_err_t;

// Parses and validates `json` (need not be NUL-terminated) into `out`.
// On success out->loaded is true: days are sorted by date and each day's
// activities by start time. On failure `out` is zeroed (loaded == false), so a
// rejected document can never be half-shown, and *err says why.
bool travel_json_parse(const char *json, size_t len, travel_trip_t *out, travel_err_t *err);

// Lower-case JSON name of a type or status ("train", "cancelled").
const char *travel_type_name(travel_type_t type);
const char *travel_status_name(travel_status_t status);
