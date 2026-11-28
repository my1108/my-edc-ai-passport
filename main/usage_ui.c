// main/usage_ui.c - see usage_ui.h.
#include "usage_ui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "home_layout.h"
#include "home_logic.h"
#include "home_net.h"
#include "home_ui.h"
#include "usage_logos.h"
#include "usage_model.h"
#include "usage_net.h"

// Palette: shared product dark theme (home_ui.c / travel_ui.c) plus low-quota red.
#define RGB_TEXT    LV_COLOR_MAKE(0xE8, 0xEC, 0xF1)
#define RGB_MUTED   LV_COLOR_MAKE(0x9A, 0xA4, 0xB2)
#define RGB_ACCENT  LV_COLOR_MAKE(0x4C, 0xC3, 0x8A)
#define RGB_WARN    LV_COLOR_MAKE(0xF0, 0xA0, 0x4B)
#define RGB_RED     LV_COLOR_MAKE(0xE0, 0x5A, 0x5A)
#define RGB_CARD    LV_COLOR_MAKE(0x17, 0x1C, 0x24)
#define RGB_HINT_BG LV_COLOR_MAKE(0x14, 0x19, 0x21)
#define RGB_DIVIDER LV_COLOR_MAKE(0x23, 0x2A, 0x34)
#define RGB_DIM     LV_COLOR_MAKE(0x4A, 0x52, 0x60)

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
#define CARD_Y0      (BODY_Y + 6)

#define CARD_PAD_X        10
#define CARD_HEAD_Y       7
#define CARD_LOGO_Y       (CARD_HEAD_Y - 1)                // 6: 18 px mark centred on 14 px cap height
#define CARD_NAME_LOGO_X  (CARD_PAD_X + USAGE_LOGO_W + 4)  // 32: 4 px gap after 18 px logo
#define CARD_NAME_LOGO_W  (146 - CARD_NAME_LOGO_X - 4)     // 110: leaves 4 px before age at x=146
#define CARD_ROWS_Y       29
#define CARD_ROW_SP       4    // 17 px font line height + 4 px = 21 px row pitch
#define CARD_ROWS_H       40

#define WIN_LBL_X    CARD_PAD_X
#define WIN_LBL_W    24
#define WIN_ERR_W    (CARD_W - 2 * CARD_PAD_X)
#define WIN_BAR_X    38
#define WIN_BAR_W    76
#define WIN_BAR_H    8
#define WIN_BAR0_Y   (CARD_ROWS_Y + 4)
#define WIN_BAR1_Y   (CARD_ROWS_Y + 25)
#define WIN_PCT_X    120
#define WIN_PCT_W    38
#define WIN_RESET_X  164
#define WIN_RESET_W  46

#define STALE_AGE_S  (30 * 60)

_Static_assert(CARD_Y0 + (USAGE_PROVIDER_MAX - 1) * CARD_PITCH + CARD_H <= HOME_HINTS_Y,
               "provider cards overlap the hint bar");
_Static_assert(CARD_X + CARD_W <= HOME_SCREEN_W, "provider card wider than screen");
_Static_assert(CARD_NAME_LOGO_X + CARD_NAME_LOGO_W + 4 <= 146, "logo-shifted name overlaps age");
_Static_assert(CARD_LOGO_Y + USAGE_LOGO_H + 4 <= CARD_ROWS_Y, "logo overlaps quota rows");
_Static_assert(WIN_BAR_X + WIN_BAR_W + 4 <= WIN_PCT_X, "bar overlaps percentage");
_Static_assert(WIN_PCT_X + WIN_PCT_W + 4 <= WIN_RESET_X, "percentage overlaps reset");
_Static_assert(WIN_RESET_X + WIN_RESET_W + CARD_PAD_X <= CARD_W, "reset overflows card");

// ---------------------------------------------------------------------------
// Const styles in flash (.rodata): 0 bytes from the 40 KB LVGL pool.
// ---------------------------------------------------------------------------

static const lv_style_const_prop_t P_DIV[] = {
    LV_STYLE_CONST_BG_COLOR(RGB_DIVIDER),
    LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
    LV_STYLE_CONST_X(HOME_GUTTER),
    LV_STYLE_CONST_Y(HOME_STATUS_H),
    LV_STYLE_CONST_WIDTH(HOME_SCREEN_W - 2 * HOME_GUTTER),
    LV_STYLE_CONST_HEIGHT(1),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_DIV, P_DIV);

static const lv_style_const_prop_t P_HINT_BAR[] = {
    LV_STYLE_CONST_BG_COLOR(RGB_HINT_BG),
    LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
    LV_STYLE_CONST_BORDER_COLOR(RGB_DIVIDER),
    LV_STYLE_CONST_BORDER_WIDTH(1),
    LV_STYLE_CONST_BORDER_SIDE(LV_BORDER_SIDE_TOP),
    LV_STYLE_CONST_X(0),
    LV_STYLE_CONST_Y(HOME_HINTS_Y),
    LV_STYLE_CONST_WIDTH(HOME_SCREEN_W),
    LV_STYLE_CONST_HEIGHT(HOME_HINTS_H),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_HINT_BAR, P_HINT_BAR);

static const lv_style_const_prop_t P_CARD[] = {
    LV_STYLE_CONST_BG_COLOR(RGB_CARD),
    LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
    LV_STYLE_CONST_RADIUS(10),
    LV_STYLE_CONST_X(CARD_X),
    LV_STYLE_CONST_Y(CARD_Y0),
    LV_STYLE_CONST_WIDTH(CARD_W),
    LV_STYLE_CONST_HEIGHT(CARD_H),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_CARD, P_CARD);

static const lv_style_const_prop_t P_TITLE[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_ACCENT),
    LV_STYLE_CONST_X(HOME_GUTTER + 4),
    LV_STYLE_CONST_Y(HOME_STATUS_TEXT_Y),
    LV_STYLE_CONST_WIDTH(136),
    LV_STYLE_CONST_HEIGHT(18),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_TITLE, P_TITLE);

static const lv_style_const_prop_t P_BATT[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_TEXT),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_BATT, P_BATT);

static const lv_style_const_prop_t P_MSG_HEAD[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_20),
    LV_STYLE_CONST_TEXT_COLOR(RGB_TEXT),
    LV_STYLE_CONST_TEXT_ALIGN(LV_TEXT_ALIGN_CENTER),
    LV_STYLE_CONST_X(TEXT_X),
    LV_STYLE_CONST_Y(BODY_Y + 84),
    LV_STYLE_CONST_WIDTH(TEXT_W),
    LV_STYLE_CONST_HEIGHT(26),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_MSG_HEAD, P_MSG_HEAD);

static const lv_style_const_prop_t P_MSG_SUB[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_MUTED),
    LV_STYLE_CONST_TEXT_ALIGN(LV_TEXT_ALIGN_CENTER),
    LV_STYLE_CONST_X(TEXT_X),
    LV_STYLE_CONST_Y(BODY_Y + 122),
    LV_STYLE_CONST_WIDTH(TEXT_W),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_MSG_SUB, P_MSG_SUB);

static const lv_style_const_prop_t P_HINT_KEY[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_ACCENT),
    LV_STYLE_CONST_TEXT_ALIGN(LV_TEXT_ALIGN_CENTER),
    LV_STYLE_CONST_Y(4),
    LV_STYLE_CONST_WIDTH(HOME_HINT_COL_W),
    LV_STYLE_CONST_HEIGHT(18),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_HINT_KEY, P_HINT_KEY);

static const lv_style_const_prop_t P_HINT_ACT[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_TEXT),
    LV_STYLE_CONST_TEXT_ALIGN(LV_TEXT_ALIGN_CENTER),
    LV_STYLE_CONST_Y(22),
    LV_STYLE_CONST_WIDTH(HOME_HINT_COL_W),
    LV_STYLE_CONST_HEIGHT(18),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_HINT_ACT, P_HINT_ACT);

static const lv_style_const_prop_t P_LOGO[] = {
    LV_STYLE_CONST_X(CARD_PAD_X),
    LV_STYLE_CONST_Y(CARD_LOGO_Y),
    LV_STYLE_CONST_WIDTH(USAGE_LOGO_W),
    LV_STYLE_CONST_HEIGHT(USAGE_LOGO_H),
    LV_STYLE_CONST_IMAGE_OPA(LV_OPA_COVER),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_LOGO, P_LOGO);

static const lv_style_const_prop_t P_NAME[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_TEXT),
    LV_STYLE_CONST_X(CARD_PAD_X),
    LV_STYLE_CONST_Y(CARD_HEAD_Y),
    LV_STYLE_CONST_WIDTH(132),
    LV_STYLE_CONST_HEIGHT(18),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_NAME, P_NAME);

static const lv_style_const_prop_t P_NAME_LOGO[] = {
    LV_STYLE_CONST_X(CARD_NAME_LOGO_X),
    LV_STYLE_CONST_WIDTH(CARD_NAME_LOGO_W),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_NAME_LOGO, P_NAME_LOGO);

static const lv_style_const_prop_t P_AGE[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_MUTED),
    LV_STYLE_CONST_TEXT_ALIGN(LV_TEXT_ALIGN_RIGHT),
    LV_STYLE_CONST_X(146),
    LV_STYLE_CONST_Y(CARD_HEAD_Y),
    LV_STYLE_CONST_WIDTH(64),
    LV_STYLE_CONST_HEIGHT(18),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_AGE, P_AGE);

static const lv_style_const_prop_t P_LBL[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_MUTED),
    LV_STYLE_CONST_TEXT_LINE_SPACE(CARD_ROW_SP),
    LV_STYLE_CONST_X(WIN_LBL_X),
    LV_STYLE_CONST_Y(CARD_ROWS_Y),
    LV_STYLE_CONST_WIDTH(WIN_LBL_W),
    LV_STYLE_CONST_HEIGHT(CARD_ROWS_H),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_LBL, P_LBL);

static const lv_style_const_prop_t P_ERR[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_MUTED),
    LV_STYLE_CONST_X(CARD_PAD_X),
    LV_STYLE_CONST_Y(CARD_ROWS_Y + 3),
    LV_STYLE_CONST_WIDTH(WIN_ERR_W),
    LV_STYLE_CONST_HEIGHT(CARD_ROWS_H - 2),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_ERR, P_ERR);

static const lv_style_const_prop_t P_BAR0[] = {
    LV_STYLE_CONST_BG_COLOR(RGB_DIVIDER),
    LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
    LV_STYLE_CONST_RADIUS(4),
    LV_STYLE_CONST_X(WIN_BAR_X),
    LV_STYLE_CONST_Y(WIN_BAR0_Y),
    LV_STYLE_CONST_WIDTH(WIN_BAR_W),
    LV_STYLE_CONST_HEIGHT(WIN_BAR_H),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_BAR0, P_BAR0);

static const lv_style_const_prop_t P_BAR1[] = {
    LV_STYLE_CONST_BG_COLOR(RGB_DIVIDER),
    LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
    LV_STYLE_CONST_RADIUS(4),
    LV_STYLE_CONST_X(WIN_BAR_X),
    LV_STYLE_CONST_Y(WIN_BAR1_Y),
    LV_STYLE_CONST_WIDTH(WIN_BAR_W),
    LV_STYLE_CONST_HEIGHT(WIN_BAR_H),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_BAR1, P_BAR1);

static const lv_style_const_prop_t P_FILL_OK[] = {
    LV_STYLE_CONST_BG_COLOR(RGB_ACCENT),
    LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
    LV_STYLE_CONST_RADIUS(4),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_FILL_OK, P_FILL_OK);

static const lv_style_const_prop_t P_FILL_WARN[] = {
    LV_STYLE_CONST_BG_COLOR(RGB_WARN),
    LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
    LV_STYLE_CONST_RADIUS(4),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_FILL_WARN, P_FILL_WARN);

static const lv_style_const_prop_t P_FILL_RED[] = {
    LV_STYLE_CONST_BG_COLOR(RGB_RED),
    LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
    LV_STYLE_CONST_RADIUS(4),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_FILL_RED, P_FILL_RED);

static const lv_style_const_prop_t P_PCT[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_TEXT),
    LV_STYLE_CONST_TEXT_ALIGN(LV_TEXT_ALIGN_RIGHT),
    LV_STYLE_CONST_TEXT_LINE_SPACE(CARD_ROW_SP),
    LV_STYLE_CONST_X(WIN_PCT_X),
    LV_STYLE_CONST_Y(CARD_ROWS_Y),
    LV_STYLE_CONST_WIDTH(WIN_PCT_W),
    LV_STYLE_CONST_HEIGHT(CARD_ROWS_H),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_PCT, P_PCT);

static const lv_style_const_prop_t P_RESET[] = {
    LV_STYLE_CONST_TEXT_FONT(&lv_font_montserrat_14),
    LV_STYLE_CONST_TEXT_COLOR(RGB_MUTED),
    LV_STYLE_CONST_TEXT_ALIGN(LV_TEXT_ALIGN_RIGHT),
    LV_STYLE_CONST_TEXT_LINE_SPACE(CARD_ROW_SP),
    LV_STYLE_CONST_X(WIN_RESET_X),
    LV_STYLE_CONST_Y(CARD_ROWS_Y),
    LV_STYLE_CONST_WIDTH(WIN_RESET_W),
    LV_STYLE_CONST_HEIGHT(CARD_ROWS_H),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_RESET, P_RESET);

// Text colour overrides (added/removed so colour changes need no local style).
static const lv_style_const_prop_t P_TXT_WARN[] = {
    LV_STYLE_CONST_TEXT_COLOR(RGB_WARN),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_TXT_WARN, P_TXT_WARN);

static const lv_style_const_prop_t P_TXT_DIM[] = {
    LV_STYLE_CONST_TEXT_COLOR(RGB_DIM),
    LV_STYLE_CONST_PROPS_END,
};
static LV_STYLE_CONST_INIT(ST_TXT_DIM, P_TXT_DIM);

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

typedef struct {
    lv_obj_t *card;
    lv_obj_t *logo;
    lv_obj_t *name;
    lv_obj_t *age;
    lv_obj_t *lbl;      // "5h\nWk" when ok; reused for error text when !ok
    lv_obj_t *bar[2];
    lv_obj_t *pct;      // 2-line "84%\n82%"
    lv_obj_t *reset;    // 2-line "2h10\n3d 4h"
    const lv_image_dsc_t *logo_src;
    int has_logo;
    char name_txt[24];
    char age_txt[16];
    char err_txt[64];
    char pct_txt[16];
    char reset_txt[32];
    int age_warn;       // 0 muted, 1 warn
    int pct_dim;        // 0 text, 1 dim
    int bar_val[2];
    int bar_tier[2];    // -1 unset, 0 ok, 1 warn, 2 red
    int ok_shown;       // -1 unknown, 0 error mode, 1 normal mode
} card_ui_t;

static struct {
    lv_obj_t *title;
    lv_obj_t *battery;
    lv_obj_t *ok_hint;
    lv_obj_t *msg_head;
    lv_obj_t *msg_sub;
    card_ui_t cards[USAGE_PROVIDER_MAX];
    char title_txt[32];
    int title_warn;
    char battery_txt[24];
    int battery_state;  // 0 text, 1 warn, 2 dim
    char ok_txt[16];
    char msg_head_txt[32];
    char msg_sub_txt[96];
    int msg_warn;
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

static lv_obj_t *make_styled_obj(lv_obj_t *parent, const lv_style_t *style) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_add_style(o, style, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *make_styled_label(lv_obj_t *parent, const lv_style_t *style, lv_label_long_mode_t mode,
                                   const char *text) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_add_style(l, style, 0);
    lv_label_set_long_mode(l, mode);
    lv_label_set_text_static(l, text);
    return l;
}

static void set_text(lv_obj_t *label, char *cache, size_t size, const char *txt) {
    if (strncmp(cache, txt, size) == 0) return;
    snprintf(cache, size, "%s", txt);
    lv_label_set_text_static(label, cache);
}

static void set_override_style(lv_obj_t *o, int *cache, int want, const lv_style_t *st) {
    if (*cache == want) return;
    *cache = want;
    if (want) lv_obj_add_style(o, st, 0);
    else lv_obj_remove_style(o, st, 0);
}

static int remaining_tier(int rem) {
    if (rem > 50) return 0;
    if (rem >= 20) return 1;
    return 2;
}

static const lv_style_t *tier_style(int tier) {
    if (tier == 0) return &ST_FILL_OK;
    if (tier == 1) return &ST_FILL_WARN;
    return &ST_FILL_RED;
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
    int state = level < 0 ? 2 : (soc < 15 ? 1 : 0);
    if (strcmp(now, s_ui.battery_txt) != 0) {
        set_text(s_ui.battery, s_ui.battery_txt, sizeof(s_ui.battery_txt), now);
        lv_obj_align(s_ui.battery, LV_ALIGN_TOP_RIGHT, -(HOME_GUTTER + 4), HOME_STATUS_TEXT_Y);
    }
    if (state != s_ui.battery_state) {
        if (s_ui.battery_state == 1) lv_obj_remove_style(s_ui.battery, &ST_TXT_WARN, 0);
        else if (s_ui.battery_state == 2) lv_obj_remove_style(s_ui.battery, &ST_TXT_DIM, 0);
        if (state == 1) lv_obj_add_style(s_ui.battery, &ST_TXT_WARN, 0);
        else if (state == 2) lv_obj_add_style(s_ui.battery, &ST_TXT_DIM, 0);
        s_ui.battery_state = state;
    }
}

// ---------------------------------------------------------------------------
// Card refresh
// ---------------------------------------------------------------------------

static void set_card_ok_mode(card_ui_t *cu, bool ok) {
    if (cu->ok_shown == (int)ok) return;
    cu->ok_shown = ok ? 1 : 0;
    show(cu->age, ok);
    show(cu->bar[0], ok);
    show(cu->bar[1], ok);
    show(cu->pct, ok);
    show(cu->reset, ok);
    if (ok) {
        lv_obj_remove_style(cu->lbl, &ST_ERR, 0);
        lv_obj_add_style(cu->lbl, &ST_LBL, 0);
        lv_label_set_long_mode(cu->lbl, LV_LABEL_LONG_CLIP);
        lv_label_set_text_static(cu->lbl, "5h\nWk");
    } else {
        lv_obj_remove_style(cu->lbl, &ST_LBL, 0);
        lv_obj_add_style(cu->lbl, &ST_ERR, 0);
        lv_label_set_long_mode(cu->lbl, LV_LABEL_LONG_WRAP);
        cu->err_txt[0] = '\0';
        lv_label_set_text_static(cu->lbl, cu->err_txt);
    }
}

static void refresh_card_bar(card_ui_t *cu, int idx, const usage_window_t *w, int64_t now_epoch, char *pout,
                             size_t psize, char *rout, size_t rsize) {
    int val = 0;
    int tier = 0;

    if (w->available) {
        float rem_f = 100.0f - w->used_percent;
        int rem = (int)(rem_f + (rem_f >= 0.0f ? 0.5f : -0.5f));
        if (rem < 0) rem = 0;
        if (rem > 100) rem = 100;
        snprintf(pout, psize, "%d%%", rem);
        val = (rem > 0 && rem < 5) ? 5 : rem;
        tier = remaining_tier(rem);
        if (w->resets_at > 0 && now_epoch > 0) {
            fmt_reset(rout, rsize, w->resets_at - now_epoch);
        } else {
            rout[0] = '\0';
        }
    } else {
        snprintf(pout, psize, "--");
        rout[0] = '\0';
    }

    if (tier != cu->bar_tier[idx]) {
        if (cu->bar_tier[idx] >= 0) {
            lv_obj_remove_style(cu->bar[idx], tier_style(cu->bar_tier[idx]), LV_PART_INDICATOR);
        }
        lv_obj_add_style(cu->bar[idx], tier_style(tier), LV_PART_INDICATOR);
        cu->bar_tier[idx] = tier;
    }
    if (val != cu->bar_val[idx]) {
        cu->bar_val[idx] = val;
        lv_bar_set_value(cu->bar[idx], val, LV_ANIM_OFF);
    }
}

static void refresh_card(card_ui_t *cu, const usage_provider_t *p, int64_t now_epoch) {
    const lv_image_dsc_t *logo = usage_logo_for_id(p->id);
    if (logo != cu->logo_src) {
        cu->logo_src = logo;
        if (logo) lv_image_set_src(cu->logo, logo);
    }
    show(cu->logo, logo != NULL);
    set_override_style(cu->name, &cu->has_logo, logo != NULL ? 1 : 0, &ST_NAME_LOGO);

    char name[sizeof(cu->name_txt)], err[sizeof(cu->err_txt)], age[16];
    home_ascii_fold(p->name[0] ? p->name : p->id, name, sizeof(name));
    set_text(cu->name, cu->name_txt, sizeof(cu->name_txt), name[0] ? name : "Provider");

    set_card_ok_mode(cu, p->ok);
    if (!p->ok) {
        home_ascii_fold(p->error[0] ? p->error : "Unavailable", err, sizeof(err));
        set_text(cu->lbl, cu->err_txt, sizeof(cu->err_txt), err);
        return;
    }

    int stale = 0;
    if (p->updated_at > 0 && now_epoch > 0) {
        int64_t age_s = now_epoch - p->updated_at;
        fmt_age(age, sizeof(age), age_s);
        if (age_s > STALE_AGE_S) stale = 1;
    } else {
        age[0] = '\0';
    }
    set_text(cu->age, cu->age_txt, sizeof(cu->age_txt), age);
    set_override_style(cu->age, &cu->age_warn, stale, &ST_TXT_WARN);

    char p0[8], p1[8], r0[12], r1[12], pbuf[16], rbuf[32];
    refresh_card_bar(cu, 0, &p->five_hour, now_epoch, p0, sizeof(p0), r0, sizeof(r0));
    refresh_card_bar(cu, 1, &p->weekly, now_epoch, p1, sizeof(p1), r1, sizeof(r1));
    snprintf(pbuf, sizeof(pbuf), "%s\n%s", p0, p1);
    snprintf(rbuf, sizeof(rbuf), "%s\n%s", r0, r1);
    set_text(cu->pct, cu->pct_txt, sizeof(cu->pct_txt), pbuf);
    set_override_style(cu->pct, &cu->pct_dim, (!p->five_hour.available && !p->weekly.available) ? 1 : 0, &ST_TXT_DIM);
    set_text(cu->reset, cu->reset_txt, sizeof(cu->reset_txt), rbuf);
}

// ---------------------------------------------------------------------------
// Public
// ---------------------------------------------------------------------------

void usage_ui_build(lv_obj_t *screen) {
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.mode = -1;

    // Status bar: title left, battery right, divider underneath.
    s_ui.title = make_styled_label(screen, &ST_TITLE, LV_LABEL_LONG_CLIP, s_ui.title_txt);
    s_ui.battery = make_styled_label(screen, &ST_BATT, LV_LABEL_LONG_CLIP, s_ui.battery_txt);
    make_styled_obj(screen, &ST_DIV);

    // Whole-screen message widgets (no bridge / loading / unreachable before first fetch).
    s_ui.msg_head = make_styled_label(screen, &ST_MSG_HEAD, LV_LABEL_LONG_CLIP, s_ui.msg_head_txt);
    s_ui.msg_sub = make_styled_label(screen, &ST_MSG_SUB, LV_LABEL_LONG_WRAP, s_ui.msg_sub_txt);
    show(s_ui.msg_head, false);
    show(s_ui.msg_sub, false);

    // Three provider cards directly on `screen` (no wrapper body container).
    for (int i = 0; i < USAGE_PROVIDER_MAX; i++) {
        card_ui_t *cu = &s_ui.cards[i];
        cu->ok_shown = -1;
        cu->bar_val[0] = cu->bar_val[1] = -1;
        cu->bar_tier[0] = cu->bar_tier[1] = -1;

        cu->card = make_styled_obj(screen, &ST_CARD);
        if (i > 0) lv_obj_set_y(cu->card, CARD_Y0 + i * CARD_PITCH);
        cu->logo = lv_image_create(cu->card);
        lv_obj_remove_style_all(cu->logo);
        lv_obj_add_style(cu->logo, &ST_LOGO, 0);
        lv_obj_remove_flag(cu->logo, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        show(cu->logo, false);
        cu->name = make_styled_label(cu->card, &ST_NAME, LV_LABEL_LONG_CLIP, cu->name_txt);
        cu->age = make_styled_label(cu->card, &ST_AGE, LV_LABEL_LONG_CLIP, cu->age_txt);
        cu->lbl = make_styled_label(cu->card, &ST_LBL, LV_LABEL_LONG_CLIP, "5h\nWk");

        for (int j = 0; j < 2; j++) {
            lv_obj_t *b = lv_bar_create(cu->card);
            lv_obj_remove_style_all(b);
            lv_obj_add_style(b, j == 0 ? &ST_BAR0 : &ST_BAR1, LV_PART_MAIN);
            lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            lv_bar_set_range(b, 0, 100);
            lv_bar_set_value(b, 0, LV_ANIM_OFF);
            cu->bar[j] = b;
        }
        cu->pct = make_styled_label(cu->card, &ST_PCT, LV_LABEL_LONG_CLIP, cu->pct_txt);
        cu->reset = make_styled_label(cu->card, &ST_RESET, LV_LABEL_LONG_CLIP, cu->reset_txt);
        show(cu->card, false);
    }

    // Hint bar: shared 3-column bar.
    static const char *const KEYS[3] = { "UP", "OK", "DOWN" };
    lv_obj_t *bar = make_styled_obj(screen, &ST_HINT_BAR);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *k = make_styled_label(bar, &ST_HINT_KEY, LV_LABEL_LONG_CLIP, KEYS[i]);
        if (i > 0) lv_obj_set_x(k, i * HOME_HINT_COL_W);
        lv_obj_t *a = make_styled_label(bar, &ST_HINT_ACT, LV_LABEL_LONG_CLIP, i == 1 ? s_ui.ok_txt : "-");
        if (i > 0) lv_obj_set_x(a, i * HOME_HINT_COL_W);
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
    set_text(s_ui.title, s_ui.title_txt, sizeof(s_ui.title_txt),
             offline ? "AI USAGE " HOME_SEP " Offline" : "AI USAGE");
    set_override_style(s_ui.title, &s_ui.title_warn, offline ? 1 : 0, &ST_TXT_WARN);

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
        int warn = 0;
        const char *sub = "Connecting to bridge";
        if (!st.configured) {
            head = "No bridge set";
            sub = "Set the bridge address\nin Setup";
        } else if (!net.wifi_connected) {
            head = "Offline";
            warn = 1;
            sub = "Connect Wi-Fi to load\nusage data";
        } else if (st.offline) {
            head = "Bridge unreachable";
            warn = 1;
            sub = "Check usage_bridge.py\nor Setup address";
        }
        set_text(s_ui.msg_head, s_ui.msg_head_txt, sizeof(s_ui.msg_head_txt), head);
        set_override_style(s_ui.msg_head, &s_ui.msg_warn, warn, &ST_TXT_WARN);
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
