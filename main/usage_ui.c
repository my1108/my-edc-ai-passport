// main/usage_ui.c - see usage_ui.h.
#include "usage_ui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "home_layout.h"
#include "home_logic.h"
#include "home_net.h"
#include "home_ui.h"
#include "usage_model.h"
#include "usage_net.h"

// Palette: shared product dark theme (home_ui.c / travel_ui.c) plus low-quota red.
#define C_BG      0x0E1116
#define C_TEXT    0xE8ECF1
#define C_MUTED   0x9AA4B2
#define C_ACCENT  0x4CC38A
#define C_WARN    0xF0A04B
#define C_RED     0xE05A5A
#define C_CARD    0x171C24
#define C_HINT_BG 0x141921
#define C_DIVIDER 0x232A34
#define C_DIM     0x4A5260

// Geometry: shared status bar and 3-key hint bar; 3 provider cards in the body.
#define BODY_Y       (HOME_STATUS_H + 2)
#define BODY_H       (HOME_HINTS_Y - BODY_Y)
#define TEXT_X       HOME_GUTTER
#define TEXT_W       (HOME_SCREEN_W - 2 * HOME_GUTTER)

#define CARD_X       10
#define CARD_W       (HOME_SCREEN_W - 2 * CARD_X)
#define CARD_H       74
#define CARD_GAP     6
#define CARD_PITCH   (CARD_H + CARD_GAP)
#define CARD_Y0      6

#define CARD_PAD_X   10
#define CARD_HEAD_Y  7
#define CARD_ERR_Y   32
#define CARD_WIN0_Y  29
#define CARD_WIN1_Y  50

#define WIN_LBL_X    CARD_PAD_X
#define WIN_BAR_X    38
#define WIN_BAR_W    76
#define WIN_BAR_H    8
#define WIN_PCT_X    120
#define WIN_PCT_W    38
#define WIN_RESET_X  164
#define WIN_RESET_W  46

#define STALE_AGE_S  (30 * 60)

_Static_assert(CARD_Y0 + (USAGE_PROVIDER_MAX - 1) * CARD_PITCH + CARD_H <= BODY_H,
               "provider cards overlap the hint bar");
_Static_assert(CARD_X + CARD_W <= HOME_SCREEN_W, "provider card wider than screen");
_Static_assert(WIN_BAR_X + WIN_BAR_W + 4 <= WIN_PCT_X, "bar overlaps percentage");
_Static_assert(WIN_PCT_X + WIN_PCT_W + 4 <= WIN_RESET_X, "percentage overlaps reset");
_Static_assert(WIN_RESET_X + WIN_RESET_W + CARD_PAD_X <= CARD_W, "reset overflows card");

typedef struct {
    lv_obj_t *lbl;
    lv_obj_t *track;
    lv_obj_t *fill;
    lv_obj_t *pct;
    lv_obj_t *reset;
    char pct_txt[8];
    char reset_txt[16];
    int pct_color;
    int fill_w;
    int fill_color;
} win_ui_t;

typedef struct {
    lv_obj_t *card;
    lv_obj_t *name;
    lv_obj_t *age;
    lv_obj_t *err;
    win_ui_t win[2];
    char name_txt[24];
    char age_txt[16];
    char err_txt[64];
    int age_color;
    int ok_shown;   // -1 unknown, 0 error mode, 1 normal mode
} card_ui_t;

static struct {
    lv_obj_t *title;
    lv_obj_t *battery;
    lv_obj_t *ok_hint;
    lv_obj_t *msg_head;
    lv_obj_t *msg_sub;
    card_ui_t cards[USAGE_PROVIDER_MAX];
    char title_txt[32];
    int title_color;
    char battery_txt[24];
    int battery_color;
    char ok_txt[16];
    char msg_head_txt[32];
    char msg_sub_txt[96];
    int msg_head_color;
    int mode;           // -1 unknown, 0 message, 1 cards
    int64_t last_gen;   // last snapshot generated_at for fallback clock
    int64_t last_gen_us;
} s_ui;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

static void show(lv_obj_t *o, bool visible) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == !visible) return;
    if (visible) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *make_box(lv_obj_t *parent, uint32_t color, int32_t radius, int32_t x, int32_t y, int32_t w,
                          int32_t h) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    return o;
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int32_t x, int32_t y, int32_t w,
                            int32_t h, lv_text_align_t align) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_pos(l, x, y);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_obj_set_style_text_align(l, align, 0);
        if (h > 0) {
            lv_obj_set_height(l, h);
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        } else {
            lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        }
    }
    lv_label_set_text(l, "");
    return l;
}

static void set_text(lv_obj_t *label, char *cache, size_t size, const char *txt) {
    if (strncmp(cache, txt, size) == 0) return;
    snprintf(cache, size, "%s", txt);
    lv_label_set_text(label, txt);
}

static void set_color(lv_obj_t *label, int *cache, uint32_t color) {
    if (*cache == (int)color) return;
    *cache = (int)color;
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
}

static uint32_t remaining_color(int rem) {
    if (rem > 50) return C_ACCENT;
    if (rem >= 20) return C_WARN;
    return C_RED;
}

static void fmt_age(char *out, size_t size, int64_t age_s) {
    if (age_s < 0) age_s = 0;
    if (age_s < 60) {
        snprintf(out, size, "now");
    } else if (age_s < 3600) {
        snprintf(out, size, "%dm ago", (int)(age_s / 60));
    } else if (age_s < 86400) {
        snprintf(out, size, "%dh ago", (int)(age_s / 3600));
    } else {
        snprintf(out, size, "%dd ago", (int)(age_s / 86400));
    }
}

static void fmt_reset(char *out, size_t size, int64_t rem_s) {
    if (rem_s <= 0) {
        snprintf(out, size, "now");
    } else if (rem_s < 3600) {
        int m = (int)((rem_s + 59) / 60);
        snprintf(out, size, "%dm", m);
    } else if (rem_s < 86400) {
        int h = (int)(rem_s / 3600);
        int m = (int)((rem_s % 3600) / 60);
        if (m == 0) snprintf(out, size, "%dh", h);
        else snprintf(out, size, "%dh%02d", h, m);
    } else {
        int d = (int)(rem_s / 86400);
        int h = (int)((rem_s % 86400) / 3600);
        if (h == 0) snprintf(out, size, "%dd", d);
        else snprintf(out, size, "%dd %dh", d, h);
    }
}

static void draw_battery(void) {
    static const char *const ICONS[5] = {
        LV_SYMBOL_BATTERY_EMPTY, LV_SYMBOL_BATTERY_1, LV_SYMBOL_BATTERY_2,
        LV_SYMBOL_BATTERY_3, LV_SYMBOL_BATTERY_FULL,
    };
    int soc = home_ui_battery();
    int level = home_battery_level(soc);
    char now[24];
    if (level < 0) {
        snprintf(now, sizeof(now), "%s", LV_SYMBOL_BATTERY_EMPTY);
    } else {
        snprintf(now, sizeof(now), "%d%%  %s", soc, ICONS[level]);
    }
    uint32_t color = level < 0 ? C_DIM : (soc < 15 ? C_WARN : C_TEXT);
    if (strcmp(now, s_ui.battery_txt) != 0) {
        set_text(s_ui.battery, s_ui.battery_txt, sizeof(s_ui.battery_txt), now);
        lv_obj_align(s_ui.battery, LV_ALIGN_TOP_RIGHT, -(HOME_GUTTER + 4), HOME_STATUS_TEXT_Y);
    }
    set_color(s_ui.battery, &s_ui.battery_color, color);
}

// ---------------------------------------------------------------------------
// Card refresh
// ---------------------------------------------------------------------------

static void refresh_window(win_ui_t *wu, const usage_window_t *w, int64_t now_epoch) {
    char ptxt[8], rtxt[16];
    uint32_t pcol = C_DIM;
    uint32_t fcol = C_DIM;
    int fw = 0;

    if (w->available) {
        float rem_f = 100.0f - w->used_percent;
        int rem = (int)(rem_f + (rem_f >= 0.0f ? 0.5f : -0.5f));
        if (rem < 0) rem = 0;
        if (rem > 100) rem = 100;
        snprintf(ptxt, sizeof(ptxt), "%d%%", rem);
        pcol = C_TEXT;
        fcol = remaining_color(rem);
        fw = (rem * WIN_BAR_W + 50) / 100;
        if (rem > 0 && fw < 4) fw = 4;
        if (w->resets_at > 0 && now_epoch > 0) {
            fmt_reset(rtxt, sizeof(rtxt), w->resets_at - now_epoch);
        } else {
            rtxt[0] = '\0';
        }
    } else {
        snprintf(ptxt, sizeof(ptxt), "--");
        rtxt[0] = '\0';
    }

    if (fw != wu->fill_w) {
        wu->fill_w = fw;
        lv_obj_set_width(wu->fill, fw);
    }
    if ((int)fcol != wu->fill_color) {
        wu->fill_color = (int)fcol;
        lv_obj_set_style_bg_color(wu->fill, lv_color_hex(fcol), 0);
    }
    set_text(wu->pct, wu->pct_txt, sizeof(wu->pct_txt), ptxt);
    set_color(wu->pct, &wu->pct_color, pcol);
    set_text(wu->reset, wu->reset_txt, sizeof(wu->reset_txt), rtxt);
}

static void set_card_ok_mode(card_ui_t *cu, bool ok) {
    if (cu->ok_shown == (int)ok) return;
    cu->ok_shown = ok ? 1 : 0;
    show(cu->age, ok);
    show(cu->err, !ok);
    for (int j = 0; j < 2; j++) {
        show(cu->win[j].lbl, ok);
        show(cu->win[j].track, ok);
        show(cu->win[j].pct, ok);
        show(cu->win[j].reset, ok);
    }
}

static void refresh_card(card_ui_t *cu, const usage_provider_t *p, int64_t now_epoch) {
    char name[sizeof(cu->name_txt)], err[sizeof(cu->err_txt)], age[16];
    home_ascii_fold(p->name[0] ? p->name : p->id, name, sizeof(name));
    set_text(cu->name, cu->name_txt, sizeof(cu->name_txt), name[0] ? name : "Provider");

    set_card_ok_mode(cu, p->ok);
    if (!p->ok) {
        home_ascii_fold(p->error[0] ? p->error : "Unavailable", err, sizeof(err));
        set_text(cu->err, cu->err_txt, sizeof(cu->err_txt), err);
        return;
    }

    uint32_t age_col = C_MUTED;
    if (p->updated_at > 0 && now_epoch > 0) {
        int64_t age_s = now_epoch - p->updated_at;
        fmt_age(age, sizeof(age), age_s);
        if (age_s > STALE_AGE_S) age_col = C_WARN;
    } else {
        age[0] = '\0';
    }
    set_text(cu->age, cu->age_txt, sizeof(cu->age_txt), age);
    set_color(cu->age, &cu->age_color, age_col);

    refresh_window(&cu->win[0], &p->five_hour, now_epoch);
    refresh_window(&cu->win[1], &p->weekly, now_epoch);
}

// ---------------------------------------------------------------------------
// Public
// ---------------------------------------------------------------------------

void usage_ui_build(lv_obj_t *screen) {
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.title_color = -1;
    s_ui.battery_color = -1;
    s_ui.msg_head_color = -1;
    s_ui.mode = -1;

    // Status bar: title left, battery right, divider underneath.
    s_ui.title = make_label(screen, &lv_font_montserrat_14, C_ACCENT, HOME_GUTTER + 4, HOME_STATUS_TEXT_Y, 136, 18,
                            LV_TEXT_ALIGN_LEFT);
    s_ui.battery = lv_label_create(screen);
    lv_obj_set_style_text_font(s_ui.battery, &lv_font_montserrat_14, 0);
    lv_label_set_text(s_ui.battery, "");
    make_box(screen, C_DIVIDER, 0, HOME_GUTTER, HOME_STATUS_H, HOME_SCREEN_W - 2 * HOME_GUTTER, 1);

    lv_obj_t *body = lv_obj_create(screen);
    lv_obj_remove_style_all(body);
    lv_obj_set_pos(body, 0, BODY_Y);
    lv_obj_set_size(body, HOME_SCREEN_W, BODY_H);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    // Whole-screen message widgets (no bridge / loading / unreachable before first fetch).
    s_ui.msg_head = make_label(body, &lv_font_montserrat_20, C_TEXT, TEXT_X, 84, TEXT_W, 26, LV_TEXT_ALIGN_CENTER);
    s_ui.msg_sub = make_label(body, &lv_font_montserrat_14, C_MUTED, TEXT_X, 122, TEXT_W, 0, LV_TEXT_ALIGN_CENTER);
    show(s_ui.msg_head, false);
    show(s_ui.msg_sub, false);

    // Three provider cards.
    static const char *const WIN_LABELS[2] = { "5h", "Wk" };
    static const int32_t WIN_Y[2] = { CARD_WIN0_Y, CARD_WIN1_Y };
    for (int i = 0; i < USAGE_PROVIDER_MAX; i++) {
        card_ui_t *cu = &s_ui.cards[i];
        cu->age_color = -1;
        cu->ok_shown = -1;
        cu->card = make_box(body, C_CARD, 10, CARD_X, CARD_Y0 + i * CARD_PITCH, CARD_W, CARD_H);
        cu->name = make_label(cu->card, &lv_font_montserrat_14, C_TEXT, CARD_PAD_X, CARD_HEAD_Y, 132, 18,
                              LV_TEXT_ALIGN_LEFT);
        cu->age = make_label(cu->card, &lv_font_montserrat_14, C_MUTED, 146, CARD_HEAD_Y, 64, 18, LV_TEXT_ALIGN_RIGHT);
        cu->err = make_label(cu->card, &lv_font_montserrat_14, C_MUTED, CARD_PAD_X, CARD_ERR_Y, CARD_W - 2 * CARD_PAD_X,
                             36, LV_TEXT_ALIGN_LEFT);
        show(cu->err, false);

        for (int j = 0; j < 2; j++) {
            win_ui_t *wu = &cu->win[j];
            wu->pct_color = -1;
            wu->fill_w = -1;
            wu->fill_color = -1;
            wu->lbl = make_label(cu->card, &lv_font_montserrat_14, C_MUTED, WIN_LBL_X, WIN_Y[j], 24, 18,
                                 LV_TEXT_ALIGN_LEFT);
            lv_label_set_text(wu->lbl, WIN_LABELS[j]);
            wu->track = make_box(cu->card, C_DIVIDER, 4, WIN_BAR_X, WIN_Y[j] + 4, WIN_BAR_W, WIN_BAR_H);
            wu->fill = make_box(wu->track, C_ACCENT, 4, 0, 0, 0, WIN_BAR_H);
            wu->pct = make_label(cu->card, &lv_font_montserrat_14, C_TEXT, WIN_PCT_X, WIN_Y[j], WIN_PCT_W, 18,
                                 LV_TEXT_ALIGN_RIGHT);
            wu->reset = make_label(cu->card, &lv_font_montserrat_14, C_MUTED, WIN_RESET_X, WIN_Y[j], WIN_RESET_W, 18,
                                   LV_TEXT_ALIGN_RIGHT);
        }
        show(cu->card, false);
    }

    // Hint bar: shared 3-column bar.
    static const char *const KEYS[3] = { "UP", "OK", "DOWN" };
    lv_obj_t *bar = make_box(screen, C_HINT_BG, 0, 0, HOME_HINTS_Y, HOME_SCREEN_W, HOME_HINTS_H);
    lv_obj_set_style_border_color(bar, lv_color_hex(C_DIVIDER), 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *k = make_label(bar, &lv_font_montserrat_14, C_ACCENT, i * HOME_HINT_COL_W, 4, HOME_HINT_COL_W, 18,
                                 LV_TEXT_ALIGN_CENTER);
        lv_label_set_text(k, KEYS[i]);
        lv_obj_t *a = make_label(bar, &lv_font_montserrat_14, C_TEXT, i * HOME_HINT_COL_W, 22, HOME_HINT_COL_W, 18,
                                 LV_TEXT_ALIGN_CENTER);
        lv_label_set_text(a, "-");
        if (i == 1) s_ui.ok_hint = a;
    }
}

void usage_ui_refresh(int64_t now_us) {
    if (!s_ui.title) return;
    draw_battery();

    home_status_t net;
    home_net_get_status(&net);
    usage_status_t st;
    usage_get_status(&st);

    bool offline = st.configured && (st.offline || !net.wifi_connected);
    if (offline) {
        set_text(s_ui.title, s_ui.title_txt, sizeof(s_ui.title_txt), "AI USAGE " HOME_SEP " Offline");
        set_color(s_ui.title, &s_ui.title_color, C_WARN);
    } else {
        set_text(s_ui.title, s_ui.title_txt, sizeof(s_ui.title_txt), "AI USAGE");
        set_color(s_ui.title, &s_ui.title_color, C_ACCENT);
    }

    set_text(s_ui.ok_hint, s_ui.ok_txt, sizeof(s_ui.ok_txt), st.configured ? "Refresh" : "-");

    bool show_cards = st.configured && st.fetched && st.snapshot.provider_count > 0;
    if (s_ui.mode != (int)show_cards) {
        s_ui.mode = show_cards ? 1 : 0;
        show(s_ui.msg_head, !show_cards);
        show(s_ui.msg_sub, !show_cards);
        if (!show_cards) {
            for (int i = 0; i < USAGE_PROVIDER_MAX; i++) show(s_ui.cards[i].card, false);
        }
    }

    if (!show_cards) {
        const char *head = "Loading...";
        uint32_t hcol = C_TEXT;
        const char *sub = "Connecting to bridge";
        if (!st.configured) {
            head = "No bridge set";
            sub = "Set the bridge address\nin Setup";
        } else if (!net.wifi_connected) {
            head = "Offline";
            hcol = C_WARN;
            sub = "Connect Wi-Fi to load\nusage data";
        } else if (st.offline) {
            head = "Bridge unreachable";
            hcol = C_WARN;
            sub = "Check usage_bridge.py\nor Setup address";
        }
        set_text(s_ui.msg_head, s_ui.msg_head_txt, sizeof(s_ui.msg_head_txt), head);
        set_color(s_ui.msg_head, &s_ui.msg_head_color, hcol);
        set_text(s_ui.msg_sub, s_ui.msg_sub_txt, sizeof(s_ui.msg_sub_txt), sub);
        return;
    }

    if (st.snapshot.generated_at > 0 && st.snapshot.generated_at != s_ui.last_gen) {
        s_ui.last_gen = st.snapshot.generated_at;
        s_ui.last_gen_us = now_us;
    }

    // Estimate current UTC epoch: wall clock if SNTP synced, else bridge generated_at + elapsed.
    int64_t now_epoch = 0;
    if (home_net_time_valid()) {
        now_epoch = (int64_t)time(NULL);
    } else if (s_ui.last_gen > 0) {
        int64_t elapsed_s = (now_us - s_ui.last_gen_us) / 1000000LL;
        if (elapsed_s < 0) elapsed_s = 0;
        now_epoch = s_ui.last_gen + elapsed_s;
    }

    size_t count = st.snapshot.provider_count;
    if (count > USAGE_PROVIDER_MAX) count = USAGE_PROVIDER_MAX;
    for (size_t i = 0; i < USAGE_PROVIDER_MAX; i++) {
        bool visible = i < count;
        show(s_ui.cards[i].card, visible);
        if (visible) refresh_card(&s_ui.cards[i], &st.snapshot.providers[i], now_epoch);
    }
}

void usage_ui_destroy(void) {
    memset(&s_ui, 0, sizeof(s_ui));
}
