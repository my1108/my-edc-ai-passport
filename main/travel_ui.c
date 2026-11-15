// main/travel_ui.c - see travel_ui.h.
#include "travel_ui.h"

#include <stdio.h>
#include <string.h>

#include "home_layout.h"
#include "home_logic.h"
#include "home_ui.h"
#include "travel_app.h"
#include "travel_json.h"
#include "travel_text.h"
#include "travel_time.h"

// Palette: the product's dark theme (home_ui.c), plus one colour per kind of
// activity so a day can be read by colour before it is read by text.
#define C_BG       0x0E1116
#define C_TEXT     0xE8ECF1
#define C_MUTED    0x9AA4B2
#define C_ACCENT   0x4CC38A
#define C_WARN     0xF0A04B
#define C_SEL      0x1E2632
#define C_HINT_BG  0x141921
#define C_DIVIDER  0x232A34
#define C_DIM      0x4A5260

// Geometry. The status bar and the hint bar match the other screens
// (home_layout.h); the body between them belongs to the current view.
#define BODY_Y        (HOME_STATUS_H + 2)
#define BODY_H        (HOME_HINTS_Y - BODY_Y)
#define TEXT_X        HOME_GUTTER
#define TEXT_W        (HOME_SCREEN_W - 2 * HOME_GUTTER)

#define ROW_X         10
#define ROW_W         216
#define ROW_H         30
#define ROW_PITCH     34
#define ROW_Y0        4
#define ROWS_VISIBLE  7

// Now screen rows, relative to the body.
#define NOW_RULE_Y    56
#define NOW_TAG_Y     64
#define NOW_TITLE_Y   88
#define NOW_TIME_Y    140
#define NOW_LINE_Y    176
#define NOW_COUNT_Y   196
#define NOW_THEN_Y    226

#define SCROLL_STEP   48    // pixels per UP/DOWN press in Details and Settings

_Static_assert(ROW_Y0 + (ROWS_VISIBLE - 1) * ROW_PITCH + ROW_H <= BODY_H, "list rows overlap the hint bar");
_Static_assert(ROW_X + ROW_W + 8 <= HOME_SCREEN_W, "no room for the list scrollbar");
_Static_assert(NOW_THEN_Y + 18 <= BODY_H, "Now screen overlaps the hint bar");
_Static_assert(NOW_TITLE_Y + 2 * 24 <= NOW_TIME_Y + 2, "Now title overlaps the time");

typedef struct {
    const char *abbr;     // badge text
    const char *name;     // shown in Details
    uint32_t color;
} type_look_t;

// The built-in fonts have no train, plane, or cutlery glyphs, so each type gets
// a coloured badge with a short word instead of an emoji.
static const type_look_t TYPES[TRAVEL_TYPE_COUNT] = {
    [TRAVEL_TYPE_OTHER] = { "PLAN", "Other", 0x9AA4B2 },
    [TRAVEL_TYPE_TRANSPORT] = { "RIDE", "Transport", 0x5AA9E6 },
    [TRAVEL_TYPE_HOTEL] = { "STAY", "Hotel", 0xB08CF0 },
    [TRAVEL_TYPE_SIGHTSEEING] = { "SEE", "Sightseeing", 0x4CC38A },
    [TRAVEL_TYPE_FOOD] = { "EAT", "Food", 0xF0A04B },
    [TRAVEL_TYPE_SHOPPING] = { "SHOP", "Shopping", 0xE87BB0 },
    [TRAVEL_TYPE_FLIGHT] = { "FLY", "Flight", 0x5AA9E6 },
    [TRAVEL_TYPE_TRAIN] = { "RAIL", "Train", 0x5AA9E6 },
    [TRAVEL_TYPE_BUS] = { "BUS", "Bus", 0x5AA9E6 },
    [TRAVEL_TYPE_WALKING] = { "WALK", "Walking", 0x7CCB6A },
    [TRAVEL_TYPE_EVENT] = { "EVENT", "Event", 0xF5C451 },
    [TRAVEL_TYPE_FREE_TIME] = { "FREE", "Free time", 0x9AA4B2 },
};

static const char *const MENU_NAMES[TRAVEL_MENU_COUNT] = {
    [TRAVEL_MENU_NOW] = "Now",           [TRAVEL_MENU_TODAY] = "Today",
    [TRAVEL_MENU_TRIP] = "Trip",         [TRAVEL_MENU_TOMORROW] = "Tomorrow",
    [TRAVEL_MENU_SAVED] = "Saved Info",  [TRAVEL_MENU_SETTINGS] = "Settings",
};

// Widgets that outlive a redraw. NULL while the app is closed.
static lv_obj_t *s_title;
static lv_obj_t *s_battery;
static lv_obj_t *s_body;
static lv_obj_t *s_hint[3];

static travel_nav_t s_nav;

// Montserrat with the built-in CJK subset as fallback, so a Japanese place
// name is drawn when the subset has it. Writable copies: the fallback pointer
// is part of the font descriptor.
static lv_font_t s_f14;
static lv_font_t s_f20;

// What the last redraw was based on.
static struct {
    int32_t now;
    bool valid;
    uint32_t generation;
} s_seen;

static char s_battery_text[24];
static int s_battery_color;
// Scratch for text conversion. One buffer is enough: all of this runs under
// the LVGL lock, and keeping it off the stack matters in the 4 KB input task.
static char s_txt[256];

// ---------------------------------------------------------------------------
// Small builders
// ---------------------------------------------------------------------------

static bool has_glyph(uint32_t cp, void *ctx) {
    lv_font_glyph_dsc_t dsc;
    memset(&dsc, 0, sizeof(dsc));
    return lv_font_get_glyph_dsc((const lv_font_t *)ctx, &dsc, cp, 0) && !dsc.is_placeholder;
}

static lv_obj_t *box(lv_obj_t *parent, uint32_t color, int32_t radius, int32_t x, int32_t y, int32_t w, int32_t h) {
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

static void set_label(lv_obj_t *label, const lv_font_t *font, const char *raw) {
    travel_text_for_font(raw, s_txt, sizeof(s_txt), has_glyph, (void *)font);
    lv_label_set_text(label, s_txt);
}

// A label at (x, y). w == 0: as wide as its text. lines > 0: exactly that many
// lines, ending in dots when the text is longer. lines == 0: wraps freely.
static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int32_t x, int32_t y, int32_t w,
                      int lines, const char *raw) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_pos(l, x, y);
    if (w > 0) {
        lv_obj_set_width(l, w);
        if (lines > 0) {
            lv_obj_set_height(l, lines * lv_font_get_line_height(font) + 2);
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        } else {
            lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        }
    }
    set_label(l, font, raw);
    return l;
}

static void upper(char *s) {
    for (; *s; s++) {
        if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 'a' + 'A');
    }
}

static void set_title(const char *raw) {
    set_label(s_title, &s_f14, raw);
}

static void set_hints(const char *up, const char *ok, const char *down) {
    lv_label_set_text(s_hint[0], up);
    lv_label_set_text(s_hint[1], ok);
    lv_label_set_text(s_hint[2], down);
}

static const type_look_t *look(const travel_activity_t *a) {
    return &TYPES[a->type < TRAVEL_TYPE_COUNT ? a->type : TRAVEL_TYPE_OTHER];
}

// What to call an activity on screen; never empty.
static const char *act_title(const travel_trip_t *t, const travel_activity_t *a) {
    const char *title = travel_act_title(t, a);
    return title[0] ? title : look(a)->name;
}

static bool is_transit(const travel_activity_t *a) {
    return a->type == TRAVEL_TYPE_TRANSPORT || a->type == TRAVEL_TYPE_FLIGHT || a->type == TRAVEL_TYPE_TRAIN ||
           a->type == TRAVEL_TYPE_BUS;
}

static void badge(lv_obj_t *parent, const travel_activity_t *a, int32_t x, int32_t y) {
    lv_obj_t *b = box(parent, look(a)->color, 6, x, y, 50, 20);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(C_BG), 0);
    lv_label_set_text(l, look(a)->abbr);
    lv_obj_center(l);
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
        travel_fmt(now, sizeof(now), "%s", LV_SYMBOL_BATTERY_EMPTY);   // gauge unavailable
    } else {
        travel_fmt(now, sizeof(now), "%d%%  %s", soc, ICONS[level]);
    }
    int color = level < 0 ? C_DIM : (soc < 15 ? C_WARN : C_TEXT);
    if (strcmp(now, s_battery_text) != 0) {
        travel_fmt(s_battery_text, sizeof(s_battery_text), "%s", now);
        lv_label_set_text(s_battery, now);
        lv_obj_align(s_battery, LV_ALIGN_TOP_RIGHT, -(HOME_GUTTER + 4), HOME_STATUS_TEXT_Y);
    }
    if (color != s_battery_color) {
        s_battery_color = color;
        lv_obj_set_style_text_color(s_battery, lv_color_hex((uint32_t)color), 0);
    }
}

// "08:12" when the sync was today, else "JAN 6 08:12".
static void fmt_sync(char *out, size_t size, const travel_ctx_t *c) {
    const travel_state_t *st = travel_app_state();
    if (!st->trip.loaded) {
        travel_fmt(out, size, "No trip loaded");
        return;
    }
    if (st->meta.sync_epoch <= 0) {
        travel_fmt(out, size, "Last sync: time unknown");
        return;
    }
    int32_t date, minute, today = 0;
    char d[12], hm[8];
    travel_local_time(&st->trip, (int32_t)(st->meta.sync_epoch / 60), &date, &minute);
    if (c->now_valid) travel_local_time(&st->trip, c->now, &today, NULL);
    travel_fmt_date(d, sizeof(d), date);
    travel_fmt_hm(hm, sizeof(hm), minute);
    if (c->now_valid && today == date) {
        travel_fmt(out, size, "Last sync: %s", hm);
    } else {
        travel_fmt(out, size, "Last sync: %s %s", d, hm);
    }
}

// ---------------------------------------------------------------------------
// Now
// ---------------------------------------------------------------------------

// A headline with a few lines of explanation, for every state without an
// activity card. `big` (may be NULL) is one large line between the two.
static void now_message(const char *headline, uint32_t color, const char *big, const char *lines) {
    int32_t y = NOW_TAG_Y + 30;
    text(s_body, &lv_font_montserrat_20, color, TEXT_X, NOW_TAG_Y + 2, TEXT_W, 1, headline);
    if (big) {
        text(s_body, &lv_font_montserrat_28, C_TEXT, TEXT_X, y, TEXT_W, 1, big);
        y += 38;
    }
    text(s_body, &s_f14, C_MUTED, TEXT_X, y, TEXT_W, 0, lines);
}

// "Tomorrow: Sapporo > Toyako\nFirst activity: 09:00 Check out"
static void fmt_next_day(char *out, size_t size, const travel_trip_t *t, const travel_now_t *n) {
    const travel_day_t *d = &t->days[n->next_day];
    const travel_activity_t *a = &t->acts[n->act];
    char when[16], hm[8];
    if (n->days_until == 1) {
        travel_fmt(when, sizeof(when), "Tomorrow");
    } else {
        travel_fmt_date(when, sizeof(when), d->date);
    }
    travel_fmt_hm(hm, sizeof(hm), a->start_min);
    const char *place = travel_str(t, d->route ? d->route : d->primary_location);
    travel_fmt(out, size, "%s:%s%s\nFirst activity: %s\n%s", when, place[0] ? " " : "", place, hm, act_title(t, a));
}

static void now_card(const travel_ctx_t *c, const travel_now_t *n) {
    const travel_trip_t *t = c->trip;
    const travel_activity_t *a = &t->acts[n->act];
    bool active = n->state == TRAVEL_NOW_ACTIVE;
    char line[96], start[8], end[8], dur[16];

    badge(s_body, a, TEXT_X, NOW_TAG_Y);
    text(s_body, &lv_font_montserrat_14, C_ACCENT, TEXT_X + 60, NOW_TAG_Y + 2, 0, 0, active ? "NOW" : "NEXT");
    if (travel_act_is_changed(t, n->act)) {
        lv_obj_t *chip = text(s_body, &lv_font_montserrat_14, C_WARN, 0, 0, 0, 0, LV_SYMBOL_WARNING " CHANGED");
        lv_obj_align(chip, LV_ALIGN_TOP_RIGHT, -TEXT_X, NOW_TAG_Y + 2);
    }
    text(s_body, &s_f20, C_TEXT, TEXT_X, NOW_TITLE_Y, TEXT_W, 2, act_title(t, a));

    travel_fmt_hm(start, sizeof(start), a->start_min);
    if (active && a->end_min != TRAVEL_NO_MIN) {
        travel_fmt_hm(end, sizeof(end), a->end_min);
        travel_fmt(line, sizeof(line), "%s - %s", start, end);
        text(s_body, &lv_font_montserrat_20, C_TEXT, TEXT_X, NOW_TIME_Y + 4, TEXT_W, 1, line);
    } else {
        text(s_body, &lv_font_montserrat_28, C_TEXT, TEXT_X, NOW_TIME_Y, TEXT_W, 1, start);
    }

    // One supporting line: when to set off, or else where it is.
    const char *place = travel_str(t, a->location_name);
    if (!active && n->leave_in != TRAVEL_T_NONE) {
        travel_fmt_hm(end, sizeof(end), a->leave_by_min);
        if (n->leave_in > 0) {
            travel_fmt_duration(dur, sizeof(dur), n->leave_in);
            travel_fmt(line, sizeof(line), "Leave by %s " HOME_SEP " in %s", end, dur);
        } else {
            travel_fmt(line, sizeof(line), "Leave by %s " HOME_SEP " go now", end);
        }
        text(s_body, &lv_font_montserrat_14, n->leave_in <= 10 ? C_WARN : C_TEXT, TEXT_X, NOW_LINE_Y, TEXT_W, 1, line);
    } else if (place[0] && strcmp(place, act_title(t, a)) != 0) {
        text(s_body, &s_f14, C_MUTED, TEXT_X, NOW_LINE_Y, TEXT_W, 1, place);
    }

    travel_fmt_duration(dur, sizeof(dur), n->minutes);
    if (active) {
        travel_fmt(line, sizeof(line), "Ends in %s", dur);
    } else if (n->state == TRAVEL_NOW_BETWEEN && !is_transit(a) && n->leave_in == TRAVEL_T_NONE) {
        travel_fmt(line, sizeof(line), "Free time: %s", dur);
    } else {
        travel_fmt(line, sizeof(line), "Starts in %s", dur);
    }
    text(s_body, &lv_font_montserrat_20, C_ACCENT, TEXT_X, NOW_COUNT_Y, TEXT_W, 1, line);

    if (n->then >= 0) {
        const travel_activity_t *then = &t->acts[n->then];
        travel_fmt_hm(start, sizeof(start), then->start_min);
        travel_fmt(line, sizeof(line), "Then: %s %s", start, act_title(t, then));
        text(s_body, &s_f14, C_MUTED, TEXT_X, NOW_THEN_Y, TEXT_W, 1, line);
    }
}

static void draw_now(const travel_ctx_t *c) {
    const travel_trip_t *t = c->trip;
    travel_now_t n = travel_now(c);
    char head[80], place[40], date[16], clock[8], big[24];
    static char msg[200];   // static: keeps the caller's stack small (LVGL lock held)

    // Status bar: where and which day. Clock: the trip's local time.
    travel_fmt(head, sizeof(head), "TRAVEL");
    travel_fmt(clock, sizeof(clock), "--:--");
    if (c->now_valid) {
        int32_t d, m;
        travel_local_time(t, c->now, &d, &m);
        travel_fmt_date(date, sizeof(date), d);
        travel_fmt_hm(clock, sizeof(clock), m);
        const char *where = "";
        if (t->loaded) {
            bool on_card = n.state == TRAVEL_NOW_ACTIVE || n.state == TRAVEL_NOW_NEXT || n.state == TRAVEL_NOW_BETWEEN;
            if (on_card) where = travel_str(t, t->acts[n.act].city);
            if (!where[0] && n.today >= 0) where = travel_str(t, t->days[n.today].primary_location);
        }
        travel_fmt(place, sizeof(place), "%s", where);
        upper(place);
        travel_fmt(head, sizeof(head), "%s%s%s", place, place[0] ? " " HOME_SEP " " : "", date);
    }
    set_title(head);
    text(s_body, &lv_font_montserrat_48, C_TEXT, TEXT_X - 2, 0, 0, 0, clock);
    if (travel_app_clock_simulated()) {
        lv_obj_t *sim = text(s_body, &lv_font_montserrat_14, C_WARN, 0, 0, 0, 0, "SIM");
        lv_obj_align(sim, LV_ALIGN_TOP_RIGHT, -TEXT_X, 30);
    }
    box(s_body, C_DIVIDER, 0, TEXT_X, NOW_RULE_Y, TEXT_W, 1);
    set_hints("Today", "Menu", n.act >= 0 ? "Details" : "-");

    switch (n.state) {
    case TRAVEL_NOW_ACTIVE:
    case TRAVEL_NOW_NEXT:
    case TRAVEL_NOW_BETWEEN:
        now_card(c, &n);
        break;
    case TRAVEL_NOW_NO_TRIP:
        now_message("NO TRIP LOADED", C_TEXT, NULL, "Connect to companion\nto sync itinerary.");
        break;
    case TRAVEL_NOW_NO_CLOCK:
        now_message("CLOCK NOT SET", C_WARN, NULL,
                    "Connect Wi-Fi once to set the time.\n\nYour itinerary is still here:\nOK, then Trip.");
        break;
    case TRAVEL_NOW_DAY_DONE:
        travel_fmt(msg, sizeof(msg), "%d %s completed\n\n", n.done_today, n.done_today == 1 ? "activity" : "activities");
        fmt_next_day(msg + strlen(msg), sizeof(msg) - strlen(msg), t, &n);
        now_message("TODAY COMPLETE", C_ACCENT, NULL, msg);
        break;
    case TRAVEL_NOW_REST_DAY:
        fmt_next_day(msg, sizeof(msg), t, &n);
        now_message("NO PLANS TODAY", C_ACCENT, NULL, msg);
        break;
    case TRAVEL_NOW_BEFORE_TRIP:
        travel_fmt(big, sizeof(big), "%d %s", (int)n.days_until, n.days_until == 1 ? "day" : "days");
        travel_fmt(msg, sizeof(msg), "%s\n\n", travel_str(t, t->name));
        fmt_next_day(msg + strlen(msg), sizeof(msg) - strlen(msg), t, &n);
        now_message("TRIP STARTS IN", C_ACCENT, big, msg);
        break;
    default:
        travel_fmt(msg, sizeof(msg), "%s\n\nNothing left on the itinerary.", travel_str(t, t->name));
        now_message("TRIP COMPLETE", C_ACCENT, NULL, msg);
        break;
    }
}

// ---------------------------------------------------------------------------
// Lists: Menu, a day, the trip's days, Saved Info
// ---------------------------------------------------------------------------

typedef struct {
    const char *lead;        // left column (time or date), NULL for none
    const char *title;
    const char *mark;        // LV_SYMBOL_* at the right edge, NULL for none
    uint32_t bar;            // colour of the type bar, 0 for none
    uint32_t color;          // title colour
    uint32_t mark_color;
    bool strike;             // cancelled
} row_t;

static void draw_row(int slot, bool selected, int32_t lead_w, const row_t *r) {
    lv_obj_t *b = box(s_body, C_SEL, 8, ROW_X, ROW_Y0 + slot * ROW_PITCH, ROW_W, ROW_H);
    if (!selected) lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    if (r->bar) box(b, r->bar, 2, 6, 6, 4, ROW_H - 12);
    int32_t x = 16;
    if (r->lead && lead_w > 0) {
        text(b, &lv_font_montserrat_14, r->color == C_TEXT ? C_MUTED : r->color, x, 6, lead_w, 1, r->lead);
        x += lead_w + 6;
    }
    lv_obj_t *title = text(b, &s_f14, r->color, x, 6, ROW_W - x - (r->mark ? 28 : 8), 1, r->title);
    if (r->strike) lv_obj_set_style_text_decor(title, LV_TEXT_DECOR_STRIKETHROUGH, 0);
    if (r->mark) text(b, &lv_font_montserrat_14, r->mark_color, ROW_W - 24, 6, 0, 0, r->mark);
}

// Scrolls the frame so its selection is visible and draws the scroll position.
static void list_frame(travel_frame_t *f, int count) {
    f->top = (int16_t)travel_list_top(f->sel, f->top, ROWS_VISIBLE, count);
    if (count <= ROWS_VISIBLE) return;
    int32_t track = (ROWS_VISIBLE - 1) * ROW_PITCH + ROW_H;
    int32_t thumb = track * ROWS_VISIBLE / count;
    box(s_body, C_DIVIDER, 1, ROW_X + ROW_W + 4, ROW_Y0, 3, track);
    box(s_body, C_MUTED, 1, ROW_X + ROW_W + 4, ROW_Y0 + (track - thumb) * f->top / (count - ROWS_VISIBLE), 3, thumb);
}

static void list_empty(const char *message) {
    lv_obj_t *l = text(s_body, &lv_font_montserrat_14, C_MUTED, TEXT_X, 90, TEXT_W, 0, message);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}

static void draw_menu(const travel_ctx_t *c, travel_frame_t *f) {
    char sync[48];
    set_title("TRAVEL PASSPORT");
    set_hints("Up", "Open", "Down");
    list_frame(f, TRAVEL_MENU_COUNT);
    for (int i = 0; i < TRAVEL_MENU_COUNT; i++) {
        row_t r = { .title = MENU_NAMES[i], .mark = LV_SYMBOL_RIGHT, .color = C_TEXT, .mark_color = C_DIM };
        draw_row(i, i == f->sel, 0, &r);
    }
    fmt_sync(sync, sizeof(sync), c);
    text(s_body, &lv_font_montserrat_14, C_MUTED, TEXT_X + 6, 212, TEXT_W - 6, 1, sync);
    text(s_body, &lv_font_montserrat_14, C_DIM, TEXT_X + 6, 228, TEXT_W - 6, 1, "Hold OK: back " HOME_SEP " Hold UP: Now");
}

static void draw_day(const travel_ctx_t *c, travel_frame_t *f) {
    const travel_trip_t *t = c->trip;
    char head[64], place[32], date[16], lead[8];
    bool listed = t->loaded && f->arg >= 0 && f->arg < t->day_count;
    set_hints("Up", "Open", "Down");
    if (!t->loaded) {
        set_title("TODAY");
        list_empty("No trip loaded");
        return;
    }
    travel_fmt_date(date, sizeof(date), f->date);
    travel_fmt(place, sizeof(place), "%s", listed ? travel_str(t, t->days[f->arg].primary_location) : "");
    upper(place);
    travel_fmt(head, sizeof(head), "%s%s%s", date, place[0] ? " " HOME_SEP " " : "", place);
    set_title(head);
    int count = listed ? t->days[f->arg].count : 0;
    if (count == 0) {
        list_empty(listed ? "No activities planned\nfor this day." : "This date is not part\nof the trip.");
        return;
    }
    list_frame(f, count);
    for (int slot = 0; slot < ROWS_VISIBLE && f->top + slot < count; slot++) {
        int act = t->days[f->arg].first + f->top + slot;
        const travel_activity_t *a = &t->acts[act];
        row_t r = { .lead = lead, .title = act_title(t, a), .bar = look(a)->color, .color = C_TEXT };
        if (a->start_min == TRAVEL_NO_MIN) {
            travel_fmt(lead, sizeof(lead), "any");
        } else {
            travel_fmt_hm(lead, sizeof(lead), a->start_min);
        }
        switch (travel_act_status(c, act)) {
        case TRAVEL_ST_COMPLETED:
            r.color = C_MUTED;
            r.bar = C_DIM;
            r.mark = LV_SYMBOL_OK;
            r.mark_color = C_DIM;
            break;
        case TRAVEL_ST_ACTIVE:
            r.color = C_ACCENT;
            r.mark = LV_SYMBOL_PLAY;
            r.mark_color = C_ACCENT;
            break;
        case TRAVEL_ST_CANCELLED:
        case TRAVEL_ST_MISSED:
            r.color = C_DIM;
            r.bar = C_DIM;
            r.strike = true;
            r.mark = LV_SYMBOL_CLOSE;
            r.mark_color = C_WARN;
            break;
        case TRAVEL_ST_CHANGED:
            r.mark = LV_SYMBOL_WARNING;
            r.mark_color = C_WARN;
            break;
        default:
            break;
        }
        draw_row(slot, f->top + slot == f->sel, 44, &r);
    }
}

static void draw_trip(const travel_ctx_t *c, travel_frame_t *f) {
    const travel_trip_t *t = c->trip;
    char head[48], lead[12];
    set_hints("Up", "Open", "Down");
    if (!t->loaded) {
        set_title("TRIP");
        list_empty("No trip loaded");
        return;
    }
    travel_fmt(head, sizeof(head), "%s", travel_str(t, t->name));
    upper(head);
    set_title(head);
    if (t->day_count == 0) {
        list_empty("This trip has no days yet.");
        return;
    }
    int today = travel_today(c);
    int32_t local_date = INT32_MIN;
    if (c->now_valid) travel_local_time(t, c->now, &local_date, NULL);
    list_frame(f, t->day_count);
    for (int slot = 0; slot < ROWS_VISIBLE && f->top + slot < t->day_count; slot++) {
        int d = f->top + slot;
        const travel_day_t *day = &t->days[d];
        const char *place = travel_str(t, day->route ? day->route : day->primary_location);
        travel_fmt_date(lead, sizeof(lead), day->date);
        row_t r = { .lead = lead, .title = place[0] ? place : (day->count ? "Planned" : "Free day"), .color = C_TEXT };
        if (d == today) {
            r.color = C_ACCENT;
            r.mark = LV_SYMBOL_GPS;
            r.mark_color = C_ACCENT;
        } else if (day->date < local_date) {
            r.color = C_MUTED;
        }
        draw_row(slot, d == f->sel, 52, &r);
    }
}

static void draw_saved(const travel_ctx_t *c, travel_frame_t *f) {
    const travel_trip_t *t = c->trip;
    char lead[12];
    int count = travel_saved_count(t);
    set_title("SAVED INFO");
    set_hints("Up", "Open", "Down");
    if (count == 0) {
        list_empty(t->loaded ? "No booking references\nin this trip." : "No trip loaded");
        return;
    }
    list_frame(f, count);
    for (int slot = 0; slot < ROWS_VISIBLE && f->top + slot < count; slot++) {
        const travel_activity_t *a = &t->acts[travel_saved_at(t, f->top + slot)];
        travel_fmt_date(lead, sizeof(lead), t->days[a->day].date);
        row_t r = { .lead = lead, .title = act_title(t, a), .bar = look(a)->color, .color = C_TEXT };
        draw_row(slot, f->top + slot == f->sel, 52, &r);
    }
}

// ---------------------------------------------------------------------------
// Details and Settings: a scrolling column of fields
// ---------------------------------------------------------------------------

static lv_obj_t *column(void) {
    lv_obj_t *o = lv_obj_create(s_body);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_set_size(o, HOME_SCREEN_W, BODY_H);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_left(o, TEXT_X, 0);
    lv_obj_set_style_pad_top(o, 4, 0);
    lv_obj_set_style_pad_bottom(o, 12, 0);
    lv_obj_set_style_pad_row(o, 2, 0);
    lv_obj_set_scroll_dir(o, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(o, lv_color_hex(C_MUTED), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(o, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(o, 7, LV_PART_SCROLLBAR);
    return o;
}

static lv_obj_t *flow(lv_obj_t *col, const lv_font_t *font, uint32_t color, const char *raw) {
    return text(col, font, color, 0, 0, TEXT_W, 0, raw);
}

// A caption with its value. Empty values are left out entirely.
static void field(lv_obj_t *col, const char *caption, const char *value) {
    if (!value || !value[0]) return;
    lv_obj_t *cap = flow(col, &lv_font_montserrat_14, C_MUTED, caption);
    lv_obj_set_style_margin_top(cap, 6, 0);
    flow(col, &s_f14, C_TEXT, value);
}

// Applies the frame's scroll step, clamped to the content.
static void column_scroll(lv_obj_t *col, travel_frame_t *f) {
    lv_obj_update_layout(col);
    int32_t max = lv_obj_get_scroll_bottom(col);
    if (max < 0) max = 0;
    int steps = (int)((max + SCROLL_STEP - 1) / SCROLL_STEP);
    if (f->sel > steps) f->sel = (int16_t)steps;
    int32_t y = f->sel * SCROLL_STEP;
    lv_obj_scroll_to_y(col, y > max ? max : y, LV_ANIM_OFF);
}

static void draw_detail(const travel_ctx_t *c, travel_frame_t *f) {
    const travel_trip_t *t = c->trip;
    static char line[160];   // static: keeps the caller's stack small (LVGL lock held)
    char date[12], a1[8], a2[8], dur[16];
    if (!t->loaded || f->arg < 0 || f->arg >= t->act_count) {
        set_title("DETAILS");
        set_hints("-", "-", "-");
        list_empty("This activity is no\nlonger in the trip.");
        return;
    }
    int act = f->arg;
    const travel_activity_t *a = &t->acts[act];
    travel_status_t st = travel_act_status(c, act);
    bool marked = travel_mark_get(c->marks, act);

    travel_fmt_date(date, sizeof(date), t->days[a->day].date);
    travel_fmt(line, sizeof(line), "%s " HOME_SEP " %s", look(a)->name, date);
    upper(line);
    set_title(line);
    set_hints("Up", st == TRAVEL_ST_CANCELLED || st == TRAVEL_ST_MISSED ? "-" : marked ? "Undo" : "Done", "Down");

    lv_obj_t *col = column();
    flow(col, &s_f20, C_TEXT, act_title(t, a));

    if (a->start_min == TRAVEL_NO_MIN) {
        travel_fmt(line, sizeof(line), "No fixed time");
    } else {
        travel_fmt_hm(a1, sizeof(a1), a->start_min);
        if (a->end_min == TRAVEL_NO_MIN) {
            travel_fmt(line, sizeof(line), "%s", a1);
        } else {
            travel_fmt_hm(a2, sizeof(a2), a->end_min);
            travel_fmt(line, sizeof(line), "%s - %s", a1, a2);
        }
    }
    flow(col, &lv_font_montserrat_20, C_ACCENT, line);

    uint32_t color = C_MUTED;
    switch (st) {
    case TRAVEL_ST_ACTIVE:
        travel_fmt_duration(dur, sizeof(dur), travel_act_end(t, act) - c->now);
        travel_fmt(line, sizeof(line), "Now " HOME_SEP " ends in %s", dur);
        color = C_ACCENT;
        break;
    case TRAVEL_ST_COMPLETED:
        travel_fmt(line, sizeof(line), "%s", marked ? LV_SYMBOL_OK " Done (marked by you)" : LV_SYMBOL_OK " Completed");
        break;
    case TRAVEL_ST_CANCELLED:
        travel_fmt(line, sizeof(line), "%s", LV_SYMBOL_CLOSE " Cancelled");
        color = C_WARN;
        break;
    case TRAVEL_ST_MISSED:
        travel_fmt(line, sizeof(line), "%s", LV_SYMBOL_CLOSE " Missed");
        color = C_WARN;
        break;
    default: {
        int32_t until = travel_time_until_activity(c, act);
        const char *word = st == TRAVEL_ST_CHANGED ? LV_SYMBOL_WARNING " Changed" : "Upcoming";
        if (until != TRAVEL_T_NONE && until > 0) {
            travel_fmt_duration(dur, sizeof(dur), until);
            travel_fmt(line, sizeof(line), "%s " HOME_SEP " in %s", word, dur);
        } else {
            travel_fmt(line, sizeof(line), "%s", word);
        }
        if (st == TRAVEL_ST_CHANGED) color = C_WARN;
        break;
    }
    }
    flow(col, &lv_font_montserrat_14, color, line);

    if (a->leave_by_min != TRAVEL_NO_MIN) {
        travel_fmt_hm(a1, sizeof(a1), a->leave_by_min);
        field(col, "Leave by", a1);
    }
    field(col, "Where", travel_str(t, a->location_name));
    field(col, "Address", travel_str(t, a->address));
    field(col, "City", travel_str(t, a->city));
    if (a->origin || a->destination) {
        // U+2192; drawn as the arrow symbol (travel_text.h).
        travel_fmt(line, sizeof(line), "%s \xE2\x86\x92 %s", a->origin ? travel_str(t, a->origin) : "?",
                 a->destination ? travel_str(t, a->destination) : "?");
        field(col, "Route", line);
    }
    travel_fmt(line, sizeof(line), "%s%s%s%s%s", travel_str(t, a->operator_name),
             a->operator_name && (a->service_name || a->service_number) ? ", " : "", travel_str(t, a->service_name),
             a->service_name && a->service_number ? " " : "", travel_str(t, a->service_number));
    field(col, "Service", line);
    field(col, "Transport", travel_str(t, a->transport_type));
    if (a->departure_min != TRAVEL_NO_MIN) {
        // The timetable as booked. A live estimate will be drawn beside it, never instead of it.
        travel_fmt_hm(a1, sizeof(a1), a->departure_min);
        if (a->arrival_min == TRAVEL_NO_MIN) {
            travel_fmt(line, sizeof(line), "Departs %s", a1);
        } else {
            travel_fmt_hm(a2, sizeof(a2), a->arrival_min);
            travel_fmt(line, sizeof(line), "Departs %s, arrives %s", a1, a2);
        }
        field(col, "Scheduled", line);
    }
    field(col, "Platform", travel_str(t, a->platform));
    field(col, "Booking reference", travel_str(t, a->booking_reference));
    field(col, "Reservation", travel_str(t, a->reservation_reference));
    field(col, "Type", look(a)->name);
    field(col, "Notes", travel_str(t, a->notes));
    column_scroll(col, f);
}

static void draw_about(const travel_ctx_t *c, travel_frame_t *f) {
    const travel_state_t *st = travel_app_state();
    const travel_trip_t *t = c->trip;
    char line[96], d1[12], d2[12];
    set_title("SETTINGS");
    set_hints("Up", "Back", "Down");
    lv_obj_t *col = column();
    if (!t->loaded) {
        flow(col, &lv_font_montserrat_20, C_TEXT, "No trip loaded");
        flow(col, &lv_font_montserrat_14, C_MUTED, "Connect to companion\nto sync itinerary.");
    } else {
        flow(col, &s_f20, C_TEXT, travel_str(t, t->name));
        travel_fmt_date(d1, sizeof(d1), t->start_date);
        travel_fmt_date(d2, sizeof(d2), t->end_date);
        travel_fmt(line, sizeof(line), "%s - %s", d1, d2);
        field(col, "Dates", line);
        travel_fmt(line, sizeof(line), "%d days, %d activities", t->day_count, t->act_count);
        field(col, "Itinerary", line);
        int off = t->utc_offset_min;
        travel_fmt(line, sizeof(line), "%s%sUTC%c%d:%02d", travel_str(t, t->timezone), t->timezone ? ", " : "",
                 off < 0 ? '-' : '+', (off < 0 ? -off : off) / 60, (off < 0 ? -off : off) % 60);
        field(col, "Timezone", line);
        if (t->home_currency || t->destination_currency) {
            travel_fmt(line, sizeof(line), "Home %s, destination %s", t->home_currency ? travel_str(t, t->home_currency) : "?",
                     t->destination_currency ? travel_str(t, t->destination_currency) : "?");
            field(col, "Currency", line);
        }
        fmt_sync(line, sizeof(line), c);
        field(col, "Sync", line);
        travel_fmt(line, sizeof(line), "%u bytes, %s", (unsigned)st->meta.length,
                 travel_app_storage_ok() ? "saved on this device" : "NOT saved (storage error)");
        field(col, "Stored trip", line);
    }
    field(col, "Clock", travel_app_clock_simulated() ? "Simulated from the console"
                        : c->now_valid ? "Set from the network" : "Not set yet");
    field(col, "Works offline", "The itinerary is kept on the device. No phone or internet is needed to read it.");
    column_scroll(col, f);
}

// ---------------------------------------------------------------------------
// Public
// ---------------------------------------------------------------------------

void travel_ui_render(void) {
    if (!s_body) return;
    travel_ctx_t c;
    travel_app_ctx(&c);
    travel_frame_t *f = travel_nav_top(&s_nav);
    lv_obj_clean(s_body);
    switch ((travel_view_t)f->view) {
    case TRAVEL_VIEW_MENU: draw_menu(&c, f); break;
    case TRAVEL_VIEW_DAY: draw_day(&c, f); break;
    case TRAVEL_VIEW_DETAIL: draw_detail(&c, f); break;
    case TRAVEL_VIEW_TRIP: draw_trip(&c, f); break;
    case TRAVEL_VIEW_SAVED: draw_saved(&c, f); break;
    case TRAVEL_VIEW_ABOUT: draw_about(&c, f); break;
    default: draw_now(&c); break;
    }
    draw_battery();
    s_seen.now = c.now;
    s_seen.valid = c.now_valid;
    s_seen.generation = travel_app_generation();
}

// A new or erased trip invalidates every row and activity index on the stack.
static void drop_stale_frames(void) {
    if (s_seen.generation != travel_app_generation()) travel_nav_reset(&s_nav);
}

void travel_ui_refresh(void) {
    if (!s_body) return;
    travel_ctx_t c;
    travel_app_ctx(&c);
    if (s_seen.generation != travel_app_generation() || c.now != s_seen.now || c.now_valid != s_seen.valid) {
        drop_stale_frames();
        travel_ui_render();
    } else {
        draw_battery();
    }
}

travel_nav_result_t travel_ui_key(travel_key_t key, bool held) {
    travel_nav_result_t none = { .changed = false, .toggle_done = -1 };
    if (!s_body) return none;
    travel_ctx_t c;
    travel_app_ctx(&c);
    drop_stale_frames();
    return travel_nav_key(&s_nav, &c, key, held);
}

bool travel_ui_back(void) {
    if (!s_body || !travel_nav_back(&s_nav)) return false;
    travel_ui_render();
    return true;
}

void travel_ui_build(lv_obj_t *screen) {
    s_f14 = lv_font_montserrat_14;
    s_f14.fallback = &lv_font_source_han_sans_sc_16_cjk;
    s_f20 = lv_font_montserrat_20;
    s_f20.fallback = &lv_font_source_han_sans_sc_16_cjk;
    s_battery_text[0] = '\0';
    s_battery_color = -1;

    // Status bar: where you are in the app on the left, battery on the right.
    s_title = lv_label_create(screen);
    lv_obj_set_style_text_font(s_title, &s_f14, 0);
    lv_obj_set_style_text_color(s_title, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_pos(s_title, HOME_GUTTER + 4, HOME_STATUS_TEXT_Y);
    lv_obj_set_size(s_title, 136, lv_font_get_line_height(&s_f14) + 2);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);
    lv_label_set_text(s_title, "");
    s_battery = lv_label_create(screen);
    lv_obj_set_style_text_font(s_battery, &lv_font_montserrat_14, 0);
    lv_label_set_text(s_battery, "");
    box(screen, C_DIVIDER, 0, HOME_GUTTER, HOME_STATUS_H, HOME_SCREEN_W - 2 * HOME_GUTTER, 1);

    s_body = lv_obj_create(screen);
    lv_obj_remove_style_all(s_body);
    lv_obj_set_pos(s_body, 0, BODY_Y);
    lv_obj_set_size(s_body, HOME_SCREEN_W, BODY_H);
    lv_obj_remove_flag(s_body, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    // Key hints: the three buttons, each with what it does on this view.
    static const char *const KEYS[3] = { "UP", "OK", "DOWN" };
    lv_obj_t *bar = box(screen, C_HINT_BG, 0, 0, HOME_HINTS_Y, HOME_SCREEN_W, HOME_HINTS_H);
    lv_obj_set_style_border_color(bar, lv_color_hex(C_DIVIDER), 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *key = text(bar, &lv_font_montserrat_14, C_ACCENT, i * HOME_HINT_COL_W, 4, HOME_HINT_COL_W, 1, KEYS[i]);
        lv_obj_set_style_text_align(key, LV_TEXT_ALIGN_CENTER, 0);
        s_hint[i] = text(bar, &lv_font_montserrat_14, C_TEXT, i * HOME_HINT_COL_W, 22, HOME_HINT_COL_W, 1, "");
        lv_obj_set_style_text_align(s_hint[i], LV_TEXT_ALIGN_CENTER, 0);
    }

    travel_nav_reset(&s_nav);   // every opening starts on Now
    travel_ui_render();
}

void travel_ui_destroy(void) {
    // The screen and every widget on it are deleted right after this.
    s_title = s_battery = s_body = NULL;
    s_hint[0] = s_hint[1] = s_hint[2] = NULL;
}
