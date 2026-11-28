// main/travel_app.c - see travel_app.h.
#include "travel_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bsp_display.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "home_net.h"
#include "sdkconfig.h"
#include "travel_json.h"
#include "travel_storage.h"
#include "travel_text.h"
#include "travel_time.h"
#include "travel_ui.h"

static const char *TAG = "travel";

#define LOCK_MS 2000

// The sample trip is linked into the firmware (EMBED_TXTFILES adds a NUL).
extern const char sample_start[] asm("_binary_travel_sample_trip_json_start");
extern const char sample_end[] asm("_binary_travel_sample_trip_json_end");

static travel_state_t s_state;      // LVGL lock (see travel_app.h)
static uint32_t s_generation;       // LVGL lock
static bool s_storage_ok;           // written once at boot

// Simulated clock for trying the trip before the travel dates. LVGL lock.
static bool s_sim;
static int32_t s_sim_base_min;      // UTC minutes at the moment it was set
static int64_t s_sim_set_us;

// Transfer in progress on the console. Console task only.
static travel_rx_t s_rx;
static char *s_rx_buf;

// ---------------------------------------------------------------------------
// Clock and context
// ---------------------------------------------------------------------------

void travel_app_ctx(travel_ctx_t *out) {
    out->trip = &s_state.trip;
    out->marks = &s_state.marks;
    if (s_sim) {
        out->now = s_sim_base_min + (int32_t)((esp_timer_get_time() - s_sim_set_us) / 60000000LL);
        out->now_valid = true;
    } else {
        out->now = (int32_t)(time(NULL) / 60);
        out->now_valid = home_net_time_valid();
    }
}

const travel_state_t *travel_app_state(void) {
    return &s_state;
}

uint32_t travel_app_generation(void) {
    return s_generation;
}

bool travel_app_clock_simulated(void) {
    return s_sim;
}

bool travel_app_storage_ok(void) {
    return s_storage_ok;
}

static int64_t sync_epoch(void) {
    return home_net_time_valid() ? (int64_t)time(NULL) : 0;
}

// ---------------------------------------------------------------------------
// Boot
// ---------------------------------------------------------------------------

// A store for a device whose flash partition is unavailable: nothing is kept.
static int null_get(const char *key, void *buf, size_t cap) {
    (void)key;
    (void)buf;
    (void)cap;
    return 0;
}

static bool null_put(const char *key, const void *data, size_t len) {
    (void)key;
    (void)data;
    (void)len;
    return true;
}

static bool null_del(const char *key) {
    (void)key;
    return true;
}

static const travel_store_t *store(void) {
    static const travel_store_t NONE = { .get = null_get, .put = null_put, .del = null_del };
    return s_storage_ok ? travel_storage() : &NONE;
}

// Runs the built-in sample through the same path a synced trip takes.
static bool load_sample(char *buf, size_t cap, travel_err_t *err) {
    size_t len = (size_t)(sample_end - sample_start);
    if (len > 0 && sample_start[len - 1] == '\0') len--;
    if (len > cap) {
        err->msg = "trip data is too large";
        return false;
    }
    memcpy(buf, sample_start, len);
    return travel_sync_trip(store(), buf, len, cap, &s_state, sync_epoch(), err);
}

void travel_app_init(void) {
    s_storage_ok = travel_storage_init();
    char *buf = malloc(TRAVEL_JSON_MAX);
    if (!buf) {
        ESP_LOGE(TAG, "no memory to load the itinerary");
        return;
    }
    travel_err_t err = { 0 };
    travel_load_t res = travel_load_trip(store(), buf, TRAVEL_JSON_MAX, &s_state, &err);
    if (res == TRAVEL_LOAD_OK) {
        ESP_LOGI(TAG, "loaded \"%s\": %d days, %d activities, %u bytes", travel_str(&s_state.trip, s_state.trip.name),
                 s_state.trip.day_count, s_state.trip.act_count, (unsigned)s_state.meta.length);
    } else if (res == TRAVEL_LOAD_NONE) {
        ESP_LOGI(TAG, "no trip stored");
#ifdef CONFIG_TRAVEL_SAMPLE_IF_EMPTY
        if (load_sample(buf, TRAVEL_JSON_MAX, &err)) {
            ESP_LOGI(TAG, "loaded the built-in sample trip");
        } else {
            ESP_LOGE(TAG, "sample trip rejected: %s", err.msg ? err.msg : "?");
        }
#endif
    } else {
        // Keep the stored bytes: they may load again after a firmware update.
        ESP_LOGE(TAG, "stored trip not usable: %s", err.msg ? err.msg : "read error");
    }
    free(buf);
    s_generation++;
}

// ---------------------------------------------------------------------------
// Apps-tray hooks
// ---------------------------------------------------------------------------

void travel_app_build(lv_obj_t *screen) {
    travel_ui_build(screen);
}

void travel_app_refresh(int64_t now_us) {
    (void)now_us;
    travel_ui_refresh();
}

void travel_app_destroy(void) {
    travel_ui_destroy();
}

void travel_app_key(home_key_t key, home_key_ev_t ev) {
    if (ev == HOME_KEY_EV_OTHER) return;
    travel_key_t k = key == HOME_KEY_UP ? TRAVEL_KEY_UP : key == HOME_KEY_DOWN ? TRAVEL_KEY_DOWN : TRAVEL_KEY_OK;
    travel_marks_t marks;
    uint32_t crc = 0;
    bool save = false;

    if (!bsp_lvgl_lock(500)) return;
    travel_nav_result_t r = travel_ui_key(k, ev == HOME_KEY_EV_LONG);
    if (r.toggle_done >= 0) {
        travel_mark_set(&s_state.marks, r.toggle_done, !travel_mark_get(&s_state.marks, r.toggle_done));
        s_generation++;
        marks = s_state.marks;
        crc = s_state.meta.crc;
        save = true;
    }
    if (r.changed || save) travel_ui_render();
    bsp_lvgl_unlock();

    // Flash write outside the LVGL lock; this is the input task, not a callback.
    if (save && s_storage_ok && !travel_save_marks(travel_storage(), crc, &marks)) {
        ESP_LOGW(TAG, "could not save the done mark");
    }
}

bool travel_app_back(void) {
    if (!bsp_lvgl_lock(500)) return true;   // busy: stay in the app rather than drop out of it
    bool went_back = travel_ui_back();
    bsp_lvgl_unlock();
    return went_back;
}

// ---------------------------------------------------------------------------
// Serial console: `travel ...`
// ---------------------------------------------------------------------------

static void print_help(void) {
    printf("\nTravel commands:\n"
           "  travel                       show the loaded trip and what is next\n"
           "  travel sample                load the built-in Hokkaido sample trip\n"
           "  travel clear                 forget the trip\n"
           "  travel now 2027-01-08T14:26  pretend it is this time (trip local time)\n"
           "  travel now real              back to the real clock\n"
           "  travel begin <bytes>         start sending a trip.json (tools/travel_push.py)\n"
           "  travel data <base64>         one piece of it\n"
           "  travel commit                validate, save, and show it\n"
           "  travel abort                 cancel the transfer\n\n");
}

static void rx_free(void) {
    free(s_rx_buf);
    s_rx_buf = NULL;
    memset(&s_rx, 0, sizeof(s_rx));
}

static const char *now_state_name(travel_now_state_t s) {
    switch (s) {
    case TRAVEL_NOW_NO_TRIP: return "no trip";
    case TRAVEL_NOW_NO_CLOCK: return "clock not set";
    case TRAVEL_NOW_ACTIVE: return "in progress";
    case TRAVEL_NOW_NEXT: return "next";
    case TRAVEL_NOW_BETWEEN: return "next (between activities)";
    case TRAVEL_NOW_DAY_DONE: return "today complete";
    case TRAVEL_NOW_REST_DAY: return "nothing planned today";
    case TRAVEL_NOW_BEFORE_TRIP: return "trip not started";
    default: return "trip complete";
    }
}

static void print_status(void) {
    char name[48] = "", title[64] = "", date[16] = "", hm[8] = "", due[16] = "";
    int days = 0, acts = 0;
    unsigned pool = 0, bytes = 0;
    bool loaded = false, valid = false, sim = false;
    int64_t synced = 0;
    travel_now_t n = { 0 };

    if (!bsp_lvgl_lock(LOCK_MS)) {
        printf("Travel: busy, try again\n");
        return;
    }
    const travel_trip_t *t = &s_state.trip;
    travel_ctx_t c;
    travel_app_ctx(&c);
    loaded = t->loaded;
    valid = c.now_valid;
    sim = s_sim;
    synced = s_state.meta.sync_epoch;
    bytes = (unsigned)s_state.meta.length;
    if (loaded) {
        travel_fmt(name, sizeof(name), "%s", travel_str(t, t->name));
        days = t->day_count;
        acts = t->act_count;
        pool = t->pool_used;
        n = travel_now(&c);
        if (n.act >= 0) {
            travel_fmt(title, sizeof(title), "%s", travel_act_title(t, &t->acts[n.act]));
            travel_fmt_duration(due, sizeof(due), n.minutes);
        }
    }
    if (valid) {
        int32_t d, m;
        travel_local_time(t, c.now, &d, &m);
        travel_fmt_date(date, sizeof(date), d);
        travel_fmt_hm(hm, sizeof(hm), m);
    }
    bsp_lvgl_unlock();

    if (!loaded) {
        printf("\nTrip     : none loaded (try: travel sample)\n");
    } else {
        printf("\nTrip     : %s, %d days, %d activities\n", name, days, acts);
        printf("Data     : %u bytes of JSON, %u of %u text bytes used, %s\n", bytes, pool, (unsigned)TRAVEL_POOL_SIZE,
               s_storage_ok ? "saved on the device" : "NOT saved (storage unavailable)");
        if (synced > 0) {
            printf("Last sync: %lld (UTC seconds)\n", (long long)synced);
        } else {
            printf("Last sync: time unknown (the clock was not set)\n");
        }
    }
    printf("Clock    : %s%s%s%s\n", valid ? date : "not set", valid ? " " : "", valid ? hm : "",
           sim ? " (simulated; 'travel now real' to stop)" : "");
    if (loaded) {
        printf("Now      : %s", now_state_name(n.state));
        if (title[0]) printf(" - %s (%s %s)", title, n.state == TRAVEL_NOW_ACTIVE ? "ends in" : "in", due);
        printf("\n");
    }
    printf("\n");
}

// "2027-01-08T14:26" (or with a space) in the trip's local time, or "real".
static void cmd_now(const char *arg) {
    char text[20];
    int32_t date, minutes;
    bool plain;
    if (strcmp(arg, "real") == 0) {
        if (bsp_lvgl_lock(LOCK_MS)) {
            s_sim = false;
            s_generation++;
            bsp_lvgl_unlock();
        }
        printf("Using the real clock.\n");
        return;
    }
    travel_fmt(text, sizeof(text), "%s", arg);
    if (strlen(text) == 16 && text[10] == ' ') text[10] = 'T';
    char day[11];
    memcpy(day, text, 10);   // text is 20 bytes, always NUL-terminated
    day[10] = '\0';
    if (!travel_parse_date(day, &date) || !travel_parse_time(text, date, &minutes, &plain) || plain) {
        printf("Error: use travel now YYYY-MM-DDTHH:MM, or travel now real\n");
        return;
    }
    if (!bsp_lvgl_lock(LOCK_MS)) {
        printf("Travel: busy, try again\n");
        return;
    }
    const travel_trip_t *t = &s_state.trip;
    int d = travel_day_for_date(t, date);
    int offset = d >= 0 ? t->days[d].utc_offset_min : t->loaded ? t->utc_offset_min : 0;
    s_sim_base_min = date * 1440 + minutes - offset;
    s_sim_set_us = esp_timer_get_time();
    s_sim = true;
    s_generation++;
    bsp_lvgl_unlock();
    printf("Clock simulated from %s (it keeps running; 'travel now real' to stop).\n", text);
}

void travel_app_summary(travel_summary_t *out) {
    memset(out, 0, sizeof(*out));
    if (!bsp_lvgl_lock(LOCK_MS)) return;
    const travel_trip_t *t = &s_state.trip;
    out->loaded = t->loaded;
    if (t->loaded) {
        travel_fmt(out->name, sizeof(out->name), "%s", travel_str(t, t->name));
        out->days = t->day_count;
        out->activities = t->act_count;
        out->sync_epoch = s_state.meta.sync_epoch;
        out->bytes = s_state.meta.length;
    }
    bsp_lvgl_unlock();
}

char *travel_app_upload_alloc(size_t len, size_t *cap) {
    *cap = 0;
    if (len == 0 || len > TRAVEL_JSON_MAX) return NULL;
    // Room for the new trip or, if it is rejected, for reading the old one back.
    size_t stored = s_state.meta.length;
    size_t size = len > stored ? len : stored;
    char *buf = malloc(size);
    if (buf) *cap = size;
    return buf;
}

bool travel_app_upload_commit(char *buf, size_t len, size_t cap, char *msg, size_t msg_size) {
    travel_err_t err = { 0 };
    if (!bsp_lvgl_lock(LOCK_MS)) {
        free(buf);
        travel_fmt(msg, msg_size, "The device is busy; try again");
        return false;
    }
    bool ok = travel_sync_trip(store(), buf, len, cap, &s_state, sync_epoch(), &err);
    s_generation++;
    bool loaded = s_state.trip.loaded;
    int days = s_state.trip.day_count, acts = s_state.trip.act_count;
    bsp_lvgl_unlock();
    free(buf);
    if (ok) {
        travel_fmt(msg, msg_size, "Trip accepted: %d days, %d activities%s.", days, acts,
                   s_storage_ok ? ", saved" : " (NOT saved: storage unavailable)");
    } else {
        travel_fmt(msg, msg_size, "Trip rejected: %s (at byte %u). %s", err.msg ? err.msg : "invalid",
                   (unsigned)err.offset, loaded ? "The previous trip is unchanged." : "No trip is loaded.");
    }
    return ok;
}

int travel_app_read_stored(char *buf, size_t cap) {
    // The stored blob only changes under the LVGL lock (a sync), so hold it.
    if (!bsp_lvgl_lock(LOCK_MS)) return -1;
    int len = store()->get(TRAVEL_KEY_TRIP, buf, cap);
    bsp_lvgl_unlock();
    return len;
}

static void cmd_sample(void) {
    char msg[160];
    size_t len = (size_t)(sample_end - sample_start), cap = 0;
    if (len > 0 && sample_start[len - 1] == '\0') len--;
    char *buf = travel_app_upload_alloc(len, &cap);
    if (!buf) {
        printf("Error: not enough memory\n");
        return;
    }
    memcpy(buf, sample_start, len);
    travel_app_upload_commit(buf, len, cap, msg, sizeof(msg));
    printf("%s\n", msg);
}

static void cmd_begin(const char *arg) {
    char *stop = NULL;
    unsigned long expect = strtoul(arg, &stop, 10);
    rx_free();
    if (!stop || *stop != '\0' || expect == 0 || expect > TRAVEL_JSON_MAX) {
        printf("Error: size must be 1..%d bytes\n", TRAVEL_JSON_MAX);
        return;
    }
    size_t cap = 0;
    travel_err_t err = { 0 };
    s_rx_buf = travel_app_upload_alloc(expect, &cap);
    if (!s_rx_buf || !travel_rx_begin(&s_rx, s_rx_buf, cap, expect, &err)) {
        printf("Error: %s\n", s_rx_buf ? err.msg : "not enough memory");
        rx_free();
        return;
    }
    printf("OK ready for %lu bytes\n", expect);
}

static void cmd_data(const char *arg) {
    uint8_t piece[300];
    travel_err_t err = { 0 };
    int n = travel_b64_decode(arg, piece, sizeof(piece));
    if (n < 0) {
        printf("Error: bad base64\n");
        rx_free();
    } else if (!travel_rx_write(&s_rx, piece, (size_t)n, &err)) {
        printf("Error: %s\n", err.msg);
        rx_free();
    } else {
        printf("OK %u/%u\n", (unsigned)s_rx.got, (unsigned)s_rx.expect);
    }
}

static void cmd_commit(void) {
    if (!travel_rx_complete(&s_rx)) {
        printf("Error: transfer incomplete (%u of %u bytes)\n", (unsigned)s_rx.got, (unsigned)s_rx.expect);
        rx_free();
        return;
    }
    char msg[160];
    travel_app_upload_commit(s_rx.buf, s_rx.got, s_rx.cap, msg, sizeof(msg));   // frees the buffer
    s_rx_buf = NULL;
    rx_free();
    printf("%s\n", msg);
}

static void cmd_clear(void) {
    if (!bsp_lvgl_lock(LOCK_MS)) {
        printf("Travel: busy, try again\n");
        return;
    }
    bool ok = travel_erase_trip(store(), &s_state);
    s_generation++;
    bsp_lvgl_unlock();
    printf(ok ? "Trip erased.\n" : "Trip removed from the screen, but erasing storage failed.\n");
}

bool travel_app_console(const char *line) {
    while (*line == ' ') line++;
    if (strncmp(line, "travel", 6) != 0 || (line[6] != '\0' && line[6] != ' ')) return false;
    const char *arg = line + 6;
    while (*arg == ' ') arg++;

    if (*arg == '\0' || strcmp(arg, "status") == 0) print_status();
    else if (strcmp(arg, "sample") == 0) cmd_sample();
    else if (strcmp(arg, "clear") == 0) cmd_clear();
    else if (strncmp(arg, "now ", 4) == 0) cmd_now(arg + 4);
    else if (strncmp(arg, "begin ", 6) == 0) cmd_begin(arg + 6);
    else if (strncmp(arg, "data ", 5) == 0) cmd_data(arg + 5);
    else if (strcmp(arg, "commit") == 0) cmd_commit();
    else if (strcmp(arg, "abort") == 0) {
        rx_free();
        printf("Transfer cancelled.\n");
    } else print_help();
    return true;
}
