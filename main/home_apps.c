// main/home_apps.c - see home_apps.h. To add an app, add one entry below.
#include "home_apps.h"

#include "home_ui.h"
#include "sdkconfig.h"
#include "spot_net.h"
#include "travel_app.h"
#include "usage_app.h"

static void spotify_key(home_key_t key, home_key_ev_t ev) {
    spot_cmd_t cmd = home_spotify_key(key, ev);
    if (cmd != SPOT_CMD_NONE) spot_send(cmd);
}

const home_app_t HOME_APPS[] = {
    {
        .name = "Travel",
        .icon = LV_SYMBOL_GPS,
        .subtitle = "Itinerary: now and next",
        .build = travel_app_build,
        .refresh = travel_app_refresh,
        .destroy = travel_app_destroy,
        // No services to start or stop: the itinerary is read from RAM.
        .set_active = NULL,
        .key = travel_app_key,
        .back = travel_app_back,
    },
    {
        .name = "Spotify",
        .icon = LV_SYMBOL_AUDIO,
        .subtitle = "Now playing + controls",
        .build = home_ui_spotify_build,
        .refresh = home_ui_spotify_refresh,
        .destroy = home_ui_spotify_destroy,
        // Polls Spotify only while its screen is open and lit (spot_net.c).
        .set_active = spot_set_active,
        .key = spotify_key,
    },
    {
        .name = "AI Usage",
        .icon = LV_SYMBOL_CHARGE,
        .subtitle = "Codex " HOME_SEP " Claude " HOME_SEP " AGY",
        .build = usage_app_build,
        .refresh = usage_app_refresh,
        .destroy = usage_app_destroy,
        // Polls the local usage bridge only while its screen is open and lit.
        .set_active = usage_app_set_active,
        .key = usage_app_key,
        .back = NULL,
    },
};

const int HOME_APP_COUNT = (int)(sizeof(HOME_APPS) / sizeof(HOME_APPS[0]));

// Travel is entry 0. With CONFIG_TRAVEL_OPEN_AT_BOOT the device wakes straight
// into its Now screen; hold OK twice to reach the home screen.
#ifdef CONFIG_TRAVEL_OPEN_AT_BOOT
const int HOME_APP_AT_BOOT = 0;
#else
const int HOME_APP_AT_BOOT = -1;
#endif

_Static_assert(sizeof(HOME_APPS) / sizeof(HOME_APPS[0]) <= HOME_APPS_MAX,
               "more apps than the tray screen has rows");
