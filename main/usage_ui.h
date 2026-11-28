// main/usage_ui.h - AI Usage screen (LVGL): 3 provider cards showing remaining
// 5-hour and weekly quota with reset countdowns, plus offline / setup states.
//
// Rendering only. Network polling and JSON parsing live in usage_net /
// usage_json; this file reads a status snapshot every 250 ms and updates only
// widgets whose text, width, or colour changed. Every function requires the
// LVGL lock (or runs inside the LVGL task).
#pragma once

#include <stdint.h>

#include "lvgl.h"

void usage_ui_build(lv_obj_t *screen);
void usage_ui_refresh(int64_t now_us);
void usage_ui_destroy(void);
