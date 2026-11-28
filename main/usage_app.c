// main/usage_app.c - see usage_app.h.
#include "usage_app.h"

#include "usage_net.h"
#include "usage_ui.h"

void usage_app_build(lv_obj_t *screen) {
    usage_ui_build(screen);
}

void usage_app_refresh(int64_t now_us) {
    usage_ui_refresh(now_us);
}

void usage_app_destroy(void) {
    usage_ui_destroy();
}

void usage_app_set_active(bool active) {
    usage_set_active(active);
}

void usage_app_key(home_key_t key, home_key_ev_t ev) {
    if (key == HOME_KEY_OK && ev == HOME_KEY_EV_CLICK) {
        usage_refresh_now();
    }
}
