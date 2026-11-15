// main/travel_nav.c - see travel_nav.h.
#include "travel_nav.h"

#include <string.h>

#define SCROLL_STEPS_MAX 60   // DETAIL / ABOUT scroll positions; the UI clamps to its content

void travel_nav_reset(travel_nav_t *nav) {
    memset(nav, 0, sizeof(*nav));
    nav->stack[0].view = TRAVEL_VIEW_NOW;
    nav->stack[0].arg = -1;
    nav->depth = 1;
}

travel_frame_t *travel_nav_top(travel_nav_t *nav) {
    if (nav->depth < 1 || nav->depth > TRAVEL_NAV_DEPTH) travel_nav_reset(nav);
    return &nav->stack[nav->depth - 1];
}

bool travel_nav_back(travel_nav_t *nav) {
    if (nav->depth <= 1) return false;
    nav->depth--;
    return true;
}

static travel_frame_t *push(travel_nav_t *nav, travel_view_t view, int arg) {
    if (nav->depth >= TRAVEL_NAV_DEPTH) return travel_nav_top(nav);   // cannot happen with the map above
    travel_frame_t *f = &nav->stack[nav->depth++];
    memset(f, 0, sizeof(*f));
    f->view = (uint8_t)view;
    f->arg = (int16_t)arg;
    return f;
}

int travel_list_top(int sel, int top, int visible, int count) {
    if (visible <= 0 || count <= visible) return 0;
    if (sel < top) top = sel;
    if (sel >= top + visible) top = sel - visible + 1;
    if (top > count - visible) top = count - visible;
    return top < 0 ? 0 : top;
}

int travel_day_default_row(const travel_ctx_t *c, int day) {
    const travel_trip_t *t = c->trip;
    if (!t || !t->loaded || day < 0 || day >= t->day_count) return 0;
    const travel_day_t *d = &t->days[day];
    int cur = travel_current_activity(c);
    if (cur >= d->first && cur < d->first + d->count) return cur - d->first;
    int next = travel_next_activity(c);
    if (next >= d->first && next < d->first + d->count) return next - d->first;
    return 0;
}

static void open_day(travel_nav_t *nav, const travel_ctx_t *c, int day, int32_t date) {
    travel_frame_t *f = push(nav, TRAVEL_VIEW_DAY, day);
    f->date = day >= 0 ? c->trip->days[day].date : date;
    f->sel = (int16_t)travel_day_default_row(c, day);
}

// Opens the day `offset` days from today (0 = today, 1 = tomorrow).
static void open_relative_day(travel_nav_t *nav, const travel_ctx_t *c, int offset) {
    const travel_trip_t *t = c->trip;
    if (!t || !t->loaded) {
        push(nav, TRAVEL_VIEW_DAY, -1);
        return;
    }
    if (!c->now_valid) {
        // Without a clock there is no "today": show the list of days instead.
        push(nav, TRAVEL_VIEW_TRIP, -1);
        return;
    }
    int32_t date;
    travel_local_time(t, c->now, &date, NULL);
    date += offset;
    open_day(nav, c, travel_day_for_date(t, date), date);
}

int travel_nav_rows(const travel_nav_t *nav, const travel_ctx_t *c) {
    const travel_trip_t *t = c->trip;
    const travel_frame_t *f = &nav->stack[nav->depth - 1];
    bool loaded = t && t->loaded;
    switch ((travel_view_t)f->view) {
    case TRAVEL_VIEW_MENU: return TRAVEL_MENU_COUNT;
    case TRAVEL_VIEW_DAY: return loaded && f->arg >= 0 && f->arg < t->day_count ? t->days[f->arg].count : 0;
    case TRAVEL_VIEW_TRIP: return loaded ? t->day_count : 0;
    case TRAVEL_VIEW_SAVED: return travel_saved_count(t);
    default: return 0;
    }
}

static void move(travel_frame_t *f, int delta, int rows) {
    int sel = f->sel + delta;
    if (sel > rows - 1) sel = rows - 1;
    if (sel < 0) sel = 0;
    f->sel = (int16_t)sel;
}

travel_nav_result_t travel_nav_key(travel_nav_t *nav, const travel_ctx_t *c, travel_key_t key, bool held) {
    travel_nav_result_t r = { .changed = true, .toggle_done = -1 };
    const travel_trip_t *t = c->trip;
    bool loaded = t && t->loaded;
    travel_frame_t *f = travel_nav_top(nav);
    int rows = travel_nav_rows(nav, c);

    if (held) {
        if (key == TRAVEL_KEY_UP) {
            travel_nav_reset(nav);          // straight home
        } else if (key == TRAVEL_KEY_OK) {
            r.changed = travel_nav_back(nav);
        } else {
            r.changed = false;
        }
        return r;
    }

    switch ((travel_view_t)f->view) {
    case TRAVEL_VIEW_NOW:
        if (key == TRAVEL_KEY_OK) {
            push(nav, TRAVEL_VIEW_MENU, -1);
        } else if (key == TRAVEL_KEY_UP) {
            open_relative_day(nav, c, 0);
        } else {
            travel_now_t now = travel_now(c);
            if (now.act >= 0) push(nav, TRAVEL_VIEW_DETAIL, now.act);
            else r.changed = false;
        }
        break;

    case TRAVEL_VIEW_MENU:
        if (key != TRAVEL_KEY_OK) {
            move(f, key == TRAVEL_KEY_UP ? -1 : 1, rows);
            break;
        }
        switch ((travel_menu_item_t)f->sel) {
        case TRAVEL_MENU_NOW: travel_nav_reset(nav); break;
        case TRAVEL_MENU_TODAY: open_relative_day(nav, c, 0); break;
        case TRAVEL_MENU_TOMORROW: open_relative_day(nav, c, 1); break;
        case TRAVEL_MENU_TRIP: push(nav, TRAVEL_VIEW_TRIP, -1)->sel = (int16_t)(travel_today(c) > 0 ? travel_today(c) : 0); break;
        case TRAVEL_MENU_SAVED: push(nav, TRAVEL_VIEW_SAVED, -1); break;
        case TRAVEL_MENU_SETTINGS: push(nav, TRAVEL_VIEW_ABOUT, -1); break;
        default: r.changed = false; break;
        }
        break;

    case TRAVEL_VIEW_TRIP:
        if (key != TRAVEL_KEY_OK) {
            move(f, key == TRAVEL_KEY_UP ? -1 : 1, rows);
        } else if (loaded && f->sel < rows) {
            open_day(nav, c, f->sel, 0);
        } else {
            r.changed = false;
        }
        break;

    case TRAVEL_VIEW_DAY:
        if (key != TRAVEL_KEY_OK) {
            move(f, key == TRAVEL_KEY_UP ? -1 : 1, rows);
        } else if (rows > 0 && f->sel < rows) {
            push(nav, TRAVEL_VIEW_DETAIL, t->days[f->arg].first + f->sel);
        } else {
            r.changed = false;
        }
        break;

    case TRAVEL_VIEW_SAVED:
        if (key != TRAVEL_KEY_OK) {
            move(f, key == TRAVEL_KEY_UP ? -1 : 1, rows);
        } else if (travel_saved_at(t, f->sel) >= 0) {
            push(nav, TRAVEL_VIEW_DETAIL, travel_saved_at(t, f->sel));
        } else {
            r.changed = false;
        }
        break;

    case TRAVEL_VIEW_DETAIL:
        if (key == TRAVEL_KEY_OK) {
            // Only something still on the plan can be ticked off.
            travel_status_t st = travel_act_status(c, f->arg);
            if (loaded && st != TRAVEL_ST_CANCELLED && st != TRAVEL_ST_MISSED) r.toggle_done = f->arg;
            else r.changed = false;
        } else {
            move(f, key == TRAVEL_KEY_UP ? -1 : 1, SCROLL_STEPS_MAX);
        }
        break;

    case TRAVEL_VIEW_ABOUT:
        if (key == TRAVEL_KEY_OK) travel_nav_back(nav);
        else move(f, key == TRAVEL_KEY_UP ? -1 : 1, SCROLL_STEPS_MAX);
        break;
    }
    return r;
}
