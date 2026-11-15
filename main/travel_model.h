// main/travel_model.h - FoloTravel itinerary data model (pure data, no logic).
//
// A trip is parsed once (travel_json.c) into this fixed-size structure and then
// only read. Nothing here depends on ESP-IDF, FreeRTOS, LVGL, or the display.
//
// Layering (each layer only knows the ones below it):
//
//   travel_ui      LVGL screens                      (firmware only)
//   travel_app     glue: clock, storage, console     (firmware only)
//   travel_nav     screen stack + key handling       (pure)
//   travel_sync    receive / validate / save / load  (pure, over travel_store_t)
//   travel_service Now/Next engine, status, lookups  (pure)
//   travel_time    civil dates, parsing, formatting  (pure)
//   travel_model   this file
//
// Memory: no heap. Every string lives once in `pool`; records hold 16-bit
// offsets into it (0 is the empty string), so an activity is 52 bytes instead
// of a few hundred. The whole trip is about 14 KB of static RAM.
//
// Times: an activity stores minutes relative to 00:00 of its day's local date
// (start_min and friends). Values above 1440 mean "after midnight, still part
// of this day" (a 00:30 night bus listed under the previous day). The service
// converts them to absolute UTC minutes with the day's UTC offset, so nothing
// compares clock strings and a day in another timezone just has its own offset.
//
// Scheduled data is never overwritten: live data (delays, phone status
// changes) and the user's "done" marks live outside these records; see
// travel_marks_t in travel_service.h.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TRAVEL_SCHEMA_VERSION 1

#define TRAVEL_MAX_DAYS   21
#define TRAVEL_MAX_ACTS   96
#define TRAVEL_POOL_SIZE  8192
// Largest trip.json accepted from storage or sync.
#define TRAVEL_JSON_MAX   (24 * 1024)

// "No time" for the int16 minute fields below.
#define TRAVEL_NO_MIN     INT16_MIN
// "No time" for absolute UTC minutes (travel_service.h).
#define TRAVEL_T_NONE     INT32_MIN

typedef uint16_t travel_str_t;   // offset into travel_trip_t.pool; 0 = empty

typedef enum {
    TRAVEL_TYPE_OTHER = 0,
    TRAVEL_TYPE_TRANSPORT,
    TRAVEL_TYPE_HOTEL,
    TRAVEL_TYPE_SIGHTSEEING,
    TRAVEL_TYPE_FOOD,
    TRAVEL_TYPE_SHOPPING,
    TRAVEL_TYPE_FLIGHT,
    TRAVEL_TYPE_TRAIN,
    TRAVEL_TYPE_BUS,
    TRAVEL_TYPE_WALKING,
    TRAVEL_TYPE_EVENT,
    TRAVEL_TYPE_FREE_TIME,
    TRAVEL_TYPE_COUNT,
} travel_type_t;

typedef enum {
    TRAVEL_ST_UPCOMING = 0,
    TRAVEL_ST_ACTIVE,
    TRAVEL_ST_COMPLETED,
    TRAVEL_ST_MISSED,
    TRAVEL_ST_CANCELLED,
    TRAVEL_ST_CHANGED,
    // In a record: no status was supplied, so it is calculated from the clock.
    TRAVEL_ST_AUTO = 0xFF,
} travel_status_t;

#define TRAVEL_ACT_HAS_COORDS 0x01

typedef struct {
    travel_str_t id;
    travel_str_t title;
    travel_str_t location_name;
    travel_str_t address;
    travel_str_t city;
    travel_str_t notes;
    travel_str_t booking_reference;
    // Transport details (future live-status lookups key on these).
    travel_str_t transport_type;
    travel_str_t operator_name;
    travel_str_t service_name;
    travel_str_t service_number;
    travel_str_t origin;
    travel_str_t destination;
    travel_str_t platform;
    travel_str_t reservation_reference;
    // Minutes from 00:00 of the day's date; TRAVEL_NO_MIN when absent.
    int16_t start_min;
    int16_t end_min;
    int16_t leave_by_min;      // when to set off, separate from the start
    int16_t departure_min;     // departure_time / scheduled_departure
    int16_t arrival_min;       // scheduled_arrival
    // For the future weather module; valid when TRAVEL_ACT_HAS_COORDS is set.
    int32_t lat_e5;
    int32_t lon_e5;
    uint8_t type;              // travel_type_t
    uint8_t status;            // travel_status_t from the data, or TRAVEL_ST_AUTO
    uint8_t day;               // index into travel_trip_t.days
    uint8_t flags;
} travel_activity_t;

typedef struct {
    int32_t date;                    // local civil date, days since 1970-01-01
    int16_t utc_offset_min;          // this day's offset (trip default if not given)
    travel_str_t primary_location;   // "Otaru"
    travel_str_t route;              // "Sapporo > Toyako" when the day has several places
    uint8_t first;                   // first activity index; activities are contiguous
    uint8_t count;                   // and sorted by start time
} travel_day_t;

typedef struct {
    bool loaded;                     // false: no (valid) trip; every other field is zero
    uint16_t schema_version;
    travel_str_t id;
    travel_str_t name;
    travel_str_t timezone;           // IANA name, informational
    travel_str_t home_currency;      // for the future currency module
    travel_str_t destination_currency;
    int32_t start_date;
    int32_t end_date;
    int16_t utc_offset_min;
    uint8_t day_count;
    uint8_t act_count;
    uint16_t pool_used;
    travel_day_t days[TRAVEL_MAX_DAYS];          // sorted by date
    travel_activity_t acts[TRAVEL_MAX_ACTS];
    char pool[TRAVEL_POOL_SIZE];
} travel_trip_t;

static inline const char *travel_str(const travel_trip_t *t, travel_str_t s) {
    return &t->pool[s];
}

// Title to show for an activity: its title, else its place, else "".
static inline const char *travel_act_title(const travel_trip_t *t, const travel_activity_t *a) {
    return travel_str(t, a->title ? a->title : a->location_name);
}
