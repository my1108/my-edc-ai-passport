// main/travel_sync.h - persistence and synchronization of the itinerary.
//
// Offline first: the trip.json that was last accepted is kept in local storage
// and is the only thing the device needs to show the itinerary. A transport
// (today the USB serial console, later BLE from the phone companion) only ever
// delivers bytes to the receive buffer; everything after that is the same:
//
//   transport ──> travel_rx_write()      receiveTripData
//                 travel_sync_trip()     validate -> save -> reload
//   boot      ──> travel_load_trip()     loadTrip
//
// Pure C over a small key/value interface (travel_store_t), so the whole flow
// runs in host tests with a RAM store. The firmware store is a dedicated NVS
// partition (travel_storage_nvs.c). Nothing here touches the UI.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "travel_json.h"
#include "travel_model.h"
#include "travel_service.h"

// ItineraryStorage: blobs by key. Implementations may block on flash.
typedef struct {
    // Copies the value into buf and returns its length; 0 when the key is
    // absent; -1 on a read error or when it does not fit in cap. With
    // buf == NULL it only returns the length.
    int (*get)(const char *key, void *buf, size_t cap);
    bool (*put)(const char *key, const void *data, size_t len);
    bool (*del)(const char *key);   // deleting an absent key succeeds
} travel_store_t;

#define TRAVEL_KEY_TRIP  "trip"    // the accepted trip.json, byte for byte
#define TRAVEL_KEY_META  "meta"    // travel_meta_blob_t
#define TRAVEL_KEY_MARKS "marks"   // the user's "done" marks for that trip

typedef struct {
    int64_t sync_epoch;   // UTC seconds of the last accepted sync; 0 = clock was not set
    uint32_t length;      // bytes of trip.json
    uint32_t crc;         // CRC-32 of trip.json; ties the marks to this exact trip
} travel_meta_t;

// The itinerary as the rest of the app sees it.
typedef struct {
    travel_trip_t trip;
    travel_marks_t marks;
    travel_meta_t meta;
} travel_state_t;

typedef enum {
    TRAVEL_LOAD_OK = 0,
    TRAVEL_LOAD_NONE,       // nothing stored yet
    TRAVEL_LOAD_INVALID,    // stored data no longer validates (*err says why)
    TRAVEL_LOAD_ERROR,      // storage read failed or the buffer is too small
} travel_load_t;

// loadTrip: reads the stored trip into `state`. `buf` is scratch space for the
// JSON text (TRAVEL_JSON_MAX covers every trip that was ever accepted). Unless
// the result is TRAVEL_LOAD_OK, `state` is left empty (trip.loaded == false).
travel_load_t travel_load_trip(const travel_store_t *store, char *buf, size_t cap, travel_state_t *state,
                               travel_err_t *err);

// syncTrip: validates the `len` bytes of trip.json in `buf`, saves them, and
// makes them the current trip. `sync_epoch` is the current UTC time, or 0 when
// the clock is not set.
//
// The new document is parsed straight into state->trip (there is no RAM for a
// second copy), so on any failure the previous trip is read back from storage
// into `state`, reusing `buf` (capacity `cap`), and false is returned with
// *err set. A rejected or unsaved sync therefore never replaces a good trip.
// The marks are cleared when the trip's content changed.
bool travel_sync_trip(const travel_store_t *store, char *buf, size_t len, size_t cap, travel_state_t *state,
                      int64_t sync_epoch, travel_err_t *err);

// Stores the marks (after the user ticks an activity) for the trip whose
// CRC is `trip_crc` (state->meta.crc).
bool travel_save_marks(const travel_store_t *store, uint32_t trip_crc, const travel_marks_t *marks);

// Forgets the trip, in storage and in `state`.
bool travel_erase_trip(const travel_store_t *store, travel_state_t *state);

// receiveTripData: collects a document that arrives in pieces.
typedef struct {
    char *buf;
    size_t cap;
    size_t expect;   // total bytes announced by the sender; 0 = no transfer open
    size_t got;
} travel_rx_t;

// Starts a transfer of `expect` bytes into `buf`. Fails when it cannot fit.
bool travel_rx_begin(travel_rx_t *rx, char *buf, size_t cap, size_t expect, travel_err_t *err);
// Appends a piece. Fails (and cancels the transfer) on overflow.
bool travel_rx_write(travel_rx_t *rx, const void *data, size_t len, travel_err_t *err);
// True once exactly `expect` bytes have arrived.
bool travel_rx_complete(const travel_rx_t *rx);

// Decodes standard base64 (with or without padding). Returns the number of
// bytes written, or -1 for invalid input or when `cap` is too small.
int travel_b64_decode(const char *in, uint8_t *out, size_t cap);

uint32_t travel_crc32(const void *data, size_t len);
