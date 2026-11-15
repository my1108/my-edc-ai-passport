// main/travel_ui.h - FoloTravel screens (LVGL): Now, Menu, a day's list,
// activity details, the trip's days, Saved Info, and Settings.
//
// Rendering only. What to show comes from travel_service (the engine) and
// travel_nav (which screen, which row); this file turns that into widgets.
// It never reads storage, the network, or a clock of its own, so drawing is
// immediate.
//
// One LVGL screen, supplied by the Apps tray. It keeps a status bar and a key
// hint bar; the area between them is rebuilt whenever the view, the selection,
// the minute, or the trip changes. Every function needs the LVGL lock (or runs
// in the LVGL task).
#pragma once

#include <stdbool.h>

#include "lvgl.h"
#include "travel_nav.h"

void travel_ui_build(lv_obj_t *screen);
void travel_ui_destroy(void);

// Called every 250 ms while the screen is lit: redraws when something changed.
void travel_ui_refresh(void);

// Applies a key to the navigation. Does not draw; call travel_ui_render().
travel_nav_result_t travel_ui_key(travel_key_t key, bool held);
void travel_ui_render(void);

// Goes back one screen and draws it. False on the Now screen.
bool travel_ui_back(void);
