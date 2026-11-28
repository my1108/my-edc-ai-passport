// main/travel_app.h - FoloTravel: the piece that joins the itinerary engine to
// this firmware (clock, flash storage, serial console, the Apps tray).
//
// Ownership and locking: the loaded itinerary (travel_state_t) lives here.
// It is loaded once in travel_app_init() before the display starts; after
// that every read or change happens with the LVGL lock held (bsp_lvgl_lock),
// because the screens read it from the LVGL task. Flash writes for a sync
// happen under that lock too: they are rare and the screen simply waits.
//
// Nothing in here uses the network. Startup never waits for Wi-Fi or
// Bluetooth; the trip comes from flash.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "home_logic.h"
#include "lvgl.h"
#include "travel_service.h"
#include "travel_sync.h"

// Mounts the itinerary storage and loads the saved trip. Blocks on flash; call
// once from app_main before the UI is created. With
// CONFIG_TRAVEL_SAMPLE_IF_EMPTY, an empty device gets the built-in sample trip.
void travel_app_init(void);

// Apps-tray hooks (home_apps.c). build/destroy/refresh: LVGL lock held or LVGL
// task. key/back: input task.
void travel_app_build(lv_obj_t *screen);
void travel_app_refresh(int64_t now_us);
void travel_app_destroy(void);
void travel_app_key(home_key_t key, home_key_ev_t ev);
// Hold OK: go back one screen. False on the Now screen, so the caller leaves
// the app.
bool travel_app_back(void);

// Serial console: handles lines that start with "travel". Returns false for
// any other line. Console task.
bool travel_app_console(const char *line);

// --- Receiving a trip.json from a transport (console, setup web page) ---
// Any worker task; these take the LVGL lock themselves and may block on flash.

// What is loaded, for a status line outside the UI.
typedef struct {
    bool loaded;
    char name[48];
    int days;
    int activities;
    int64_t sync_epoch;    // 0 when the clock was not set at sync time
    uint32_t bytes;        // size of the stored trip.json
} travel_summary_t;

void travel_app_summary(travel_summary_t *out);

// Allocates the buffer for an incoming trip.json of `len` bytes. It is made
// large enough to read the current trip back if the new one is rejected.
// Returns NULL (with *cap = 0) when len is 0, over TRAVEL_JSON_MAX, or there
// is no memory. Release it with travel_app_upload_commit or free().
char *travel_app_upload_alloc(size_t len, size_t *cap);

// Validates, saves, and shows the `len` bytes in `buf`, then frees `buf`.
// Writes a one-line result into `msg` ("Trip accepted: ..." or
// "Trip rejected: ..."). On rejection the previous trip stays in place.
bool travel_app_upload_commit(char *buf, size_t len, size_t cap, char *msg, size_t msg_size);

// Copies the stored trip.json into `buf`. Returns its length, 0 when there is
// none, or -1 when it does not fit or cannot be read.
int travel_app_read_stored(char *buf, size_t cap);

// --- For travel_ui.c; LVGL lock held ---

// The current instant and trip for the engine.
void travel_app_ctx(travel_ctx_t *out);
const travel_state_t *travel_app_state(void);
// Changes whenever the trip or the marks change, so the UI knows to redraw.
uint32_t travel_app_generation(void);
// True while the clock is being simulated from the console (`travel now ...`).
bool travel_app_clock_simulated(void);
// False when the trip could not be saved to flash (it is then RAM only).
bool travel_app_storage_ok(void);
