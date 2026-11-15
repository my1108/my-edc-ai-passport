// main/travel_sync.c - see travel_sync.h.
#include "travel_sync.h"

#include <string.h>

#define META_MAGIC   0x54524950u   // "TRIP"
#define META_VERSION 1

// Fixed-layout records written to storage (little-endian, no implicit padding).
typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t schema;
    int64_t sync_epoch;
    uint32_t length;
    uint32_t crc;
} travel_meta_blob_t;

typedef struct {
    uint32_t trip_crc;
    uint8_t done[sizeof(((travel_marks_t *)0)->done)];
} travel_marks_blob_t;

_Static_assert(sizeof(travel_meta_blob_t) == 24, "meta blob layout changed");

uint32_t travel_crc32(const void *data, size_t len) {
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void set_error(travel_err_t *err, const char *msg) {
    if (err) {
        err->msg = msg;
        err->offset = 0;
    }
}

static void clear_state(travel_state_t *state) {
    memset(state, 0, sizeof(*state));
}

travel_load_t travel_load_trip(const travel_store_t *store, char *buf, size_t cap, travel_state_t *state,
                               travel_err_t *err) {
    clear_state(state);
    set_error(err, NULL);
    int len = store->get(TRAVEL_KEY_TRIP, NULL, 0);
    if (len == 0) return TRAVEL_LOAD_NONE;
    if (len < 0 || (size_t)len > cap || store->get(TRAVEL_KEY_TRIP, buf, cap) != len) {
        set_error(err, "could not read the stored trip");
        return TRAVEL_LOAD_ERROR;
    }
    if (!travel_json_parse(buf, (size_t)len, &state->trip, err)) return TRAVEL_LOAD_INVALID;

    state->meta.length = (uint32_t)len;
    state->meta.crc = travel_crc32(buf, (size_t)len);
    travel_meta_blob_t meta;
    if (store->get(TRAVEL_KEY_META, &meta, sizeof(meta)) == (int)sizeof(meta) && meta.magic == META_MAGIC &&
        meta.version == META_VERSION && meta.crc == state->meta.crc) {
        state->meta.sync_epoch = meta.sync_epoch;
    }
    // Marks made for another version of the trip would tick the wrong rows.
    travel_marks_blob_t marks;
    if (store->get(TRAVEL_KEY_MARKS, &marks, sizeof(marks)) == (int)sizeof(marks) &&
        marks.trip_crc == state->meta.crc) {
        memcpy(state->marks.done, marks.done, sizeof(marks.done));
    }
    return TRAVEL_LOAD_OK;
}

bool travel_sync_trip(const travel_store_t *store, char *buf, size_t len, size_t cap, travel_state_t *state,
                      int64_t sync_epoch, travel_err_t *err) {
    travel_err_t ignored;
    uint32_t old_crc = state->meta.crc;
    bool had_trip = state->trip.loaded;
    set_error(err, NULL);

    if (!travel_json_parse(buf, len, &state->trip, err)) {
        travel_load_trip(store, buf, cap, state, &ignored);   // put the previous trip back
        return false;
    }
    travel_meta_blob_t meta = {
        .magic = META_MAGIC,
        .version = META_VERSION,
        .schema = state->trip.schema_version,
        .sync_epoch = sync_epoch,
        .length = (uint32_t)len,
        .crc = travel_crc32(buf, len),
    };
    bool same = had_trip && meta.crc == old_crc;
    // Trip first: if power is lost before the meta is written, the trip still
    // loads (travel_load_trip only trusts a meta whose CRC matches).
    if (!store->put(TRAVEL_KEY_TRIP, buf, len) || !store->put(TRAVEL_KEY_META, &meta, sizeof(meta))) {
        travel_load_trip(store, buf, cap, state, &ignored);
        set_error(err, "could not save the trip to storage");
        return false;
    }
    if (!same) {
        store->del(TRAVEL_KEY_MARKS);
        memset(&state->marks, 0, sizeof(state->marks));
    }
    state->meta.sync_epoch = sync_epoch;
    state->meta.length = meta.length;
    state->meta.crc = meta.crc;
    return true;
}

bool travel_save_marks(const travel_store_t *store, uint32_t trip_crc, const travel_marks_t *marks) {
    travel_marks_blob_t blob = { .trip_crc = trip_crc };
    memcpy(blob.done, marks->done, sizeof(blob.done));
    return store->put(TRAVEL_KEY_MARKS, &blob, sizeof(blob));
}

bool travel_erase_trip(const travel_store_t *store, travel_state_t *state) {
    bool ok = store->del(TRAVEL_KEY_TRIP);
    ok = store->del(TRAVEL_KEY_META) && ok;
    ok = store->del(TRAVEL_KEY_MARKS) && ok;
    clear_state(state);
    return ok;
}

bool travel_rx_begin(travel_rx_t *rx, char *buf, size_t cap, size_t expect, travel_err_t *err) {
    memset(rx, 0, sizeof(*rx));
    if (!buf || expect == 0 || expect > cap || expect > TRAVEL_JSON_MAX) {
        set_error(err, "trip data is too large");
        return false;
    }
    rx->buf = buf;
    rx->cap = cap;
    rx->expect = expect;
    set_error(err, NULL);
    return true;
}

bool travel_rx_write(travel_rx_t *rx, const void *data, size_t len, travel_err_t *err) {
    if (rx->expect == 0) {
        set_error(err, "no transfer in progress");
        return false;
    }
    if (len > rx->expect - rx->got) {
        rx->expect = rx->got = 0;
        set_error(err, "more data than announced");
        return false;
    }
    memcpy(rx->buf + rx->got, data, len);
    rx->got += len;
    return true;
}

bool travel_rx_complete(const travel_rx_t *rx) {
    return rx->expect > 0 && rx->got == rx->expect;
}

int travel_b64_decode(const char *in, uint8_t *out, size_t cap) {
    uint32_t acc = 0;
    int bits = 0;
    size_t n = 0;
    for (; *in && *in != '='; in++) {
        int v;
        char ch = *in;
        if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
        else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
        else if (ch == '+') v = 62;
        else if (ch == '/') v = 63;
        else return -1;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= cap) return -1;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    for (; *in; in++) {
        if (*in != '=') return -1;   // only padding may follow
    }
    return (int)n;
}
