// main/travel_storage.h - ItineraryStorage on flash.
//
// The itinerary has its own NVS partition ("travel", 64 KB, partitions.csv)
// instead of sharing the 24 KB default one with Wi-Fi and Spotify settings: a
// trip.json is up to 24 KB, and NVS needs room for the old and the new copy
// while it replaces a blob. Keeping it apart also means a trip can never crowd
// out the Wi-Fi password.
//
// All functions may block on flash: call them from a worker task, never from a
// button callback or the LVGL task.
#pragma once

#include <stdbool.h>

#include "travel_sync.h"

// Mounts the partition. If it has never been formatted (first boot after
// flashing) or is from an incompatible NVS version, only this partition is
// erased and mounted again. Returns false when it stays unavailable; the
// itinerary then works from RAM until the next restart.
bool travel_storage_init(void);

// The store for travel_load_trip / travel_sync_trip. Valid after a successful
// travel_storage_init().
const travel_store_t *travel_storage(void);
