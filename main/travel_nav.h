// main/travel_nav.h - the travel app's screen stack and three-key handling.
//
// Pure C (host tests: tests/test_travel.c). The UI draws whatever frame is on
// top of the stack; it holds no navigation state of its own.
//
//   NOW ── OK ──> MENU ─┬─ Now        (back to NOW)
//    │                  ├─ Today      -> DAY
//    │ UP: Today        ├─ Trip       -> TRIP ── OK ──> DAY
//    │ DOWN: Details    ├─ Tomorrow   -> DAY
//    ▼                  ├─ Saved Info -> SAVED ── OK ──> DETAIL
//   DAY ── OK ──> DETAIL└─ Settings   -> ABOUT
//
// Keys: UP / DOWN move the selection (clamped) or scroll; OK opens.
//       In DETAIL, OK marks the activity done / not done.
//       Hold OK goes back one level (travel_nav_back; from NOW the caller
//       leaves the app). Hold UP returns straight to NOW.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "travel_service.h"

typedef enum {
    TRAVEL_VIEW_NOW = 0,
    TRAVEL_VIEW_MENU,
    TRAVEL_VIEW_DAY,      // arg = day index, or -1 for a date the trip does not list
    TRAVEL_VIEW_DETAIL,   // arg = activity index
    TRAVEL_VIEW_TRIP,
    TRAVEL_VIEW_SAVED,
    TRAVEL_VIEW_ABOUT,
} travel_view_t;

typedef enum {
    TRAVEL_MENU_NOW = 0,
    TRAVEL_MENU_TODAY,
    TRAVEL_MENU_TRIP,
    TRAVEL_MENU_TOMORROW,
    TRAVEL_MENU_SAVED,
    TRAVEL_MENU_SETTINGS,
    TRAVEL_MENU_COUNT,
} travel_menu_item_t;

typedef enum {
    TRAVEL_KEY_UP = 0,
    TRAVEL_KEY_DOWN,
    TRAVEL_KEY_OK,
} travel_key_t;

typedef struct {
    uint8_t view;     // travel_view_t
    int16_t sel;      // selected row; in DETAIL and ABOUT the scroll step
    int16_t top;      // first visible row (kept by travel_list_top)
    int16_t arg;
    int32_t date;     // DAY: the civil date shown (also valid when arg is -1)
} travel_frame_t;

#define TRAVEL_NAV_DEPTH 6

typedef struct {
    travel_frame_t stack[TRAVEL_NAV_DEPTH];   // stack[0] is always NOW
    int depth;                                // frames in use, >= 1
} travel_nav_t;

typedef struct {
    bool changed;       // redraw
    int toggle_done;    // activity whose "done" mark must be flipped, or -1
} travel_nav_result_t;

void travel_nav_reset(travel_nav_t *nav);
travel_frame_t *travel_nav_top(travel_nav_t *nav);

// Handles one key. `held` is a long press.
travel_nav_result_t travel_nav_key(travel_nav_t *nav, const travel_ctx_t *c, travel_key_t key, bool held);

// Goes back one level. Returns false at NOW (nothing to go back to).
bool travel_nav_back(travel_nav_t *nav);

// Rows in the top frame's list (0 for views that are not lists).
int travel_nav_rows(const travel_nav_t *nav, const travel_ctx_t *c);

// Keeps `sel` inside a window of `visible` rows; returns the new first row.
int travel_list_top(int sel, int top, int visible, int count);

// Row to preselect when a day is opened: the activity in progress, else the
// next one of that day, else the first row.
int travel_day_default_row(const travel_ctx_t *c, int day);
