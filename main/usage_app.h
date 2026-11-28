// main/usage_app.h - AI Usage app glue for the Apps tray (home_apps.c).
//
// Wires usage_ui (LVGL) and usage_net (LAN bridge polling) into the home_app_t
// lifecycle. Keys: OK click triggers an immediate refresh; hold OK leaves the
// app back to the tray; UP and DOWN are unused.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "home_logic.h"
#include "lvgl.h"

void usage_app_build(lv_obj_t *screen);
void usage_app_refresh(int64_t now_us);
void usage_app_destroy(void);
void usage_app_set_active(bool active);
void usage_app_key(home_key_t key, home_key_ev_t ev);
