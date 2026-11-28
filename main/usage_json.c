#include "usage_json.h"

#include <stdio.h>
#include <string.h>

#include "home_json.h"

// The end of year 9999 fits exactly in a double and in int64_t.
#define MAX_EPOCH 253402300799.0

static bool epoch(const char *json, const char *key, int minimum, int64_t *out) {
    double value;
    if (!home_json_number(json, key, &value) || !(value >= minimum && value <= MAX_EPOCH)) return false;
    *out = (int64_t)value;
    return value == (double)*out;
}

static bool parse_window(const char *json, const char *key, usage_window_t *out) {
    if (home_json_null(json, key)) return true;
    const char *window = home_json_value(json, key);
    double used;
    if (!window || *window != '{' || !home_json_number(window, "used_percent", &used) ||
        !(used >= 0 && used <= 100) || !epoch(window, "resets_at", 0, &out->resets_at)) {
        return false;
    }
    out->used_percent = (float)used;
    out->available = true;
    return true;
}

static bool parse_provider(const char *json, usage_provider_t *out) {
    if (!json || *json != '{' ||
        !home_json_string(json, "id", out->id, sizeof(out->id)) || !out->id[0] ||
        !home_json_string(json, "name", out->name, sizeof(out->name)) || !out->name[0] ||
        !home_json_bool(json, "ok", &out->ok)) {
        return false;
    }
    if (out->ok) {
        if (!home_json_null(json, "error")) return false;
    } else if (!home_json_string(json, "error", out->error, sizeof(out->error)) || !out->error[0]) {
        return false;
    }
    if (!home_json_null(json, "updated_at") && !epoch(json, "updated_at", 1, &out->updated_at)) {
        return false;
    }
    return parse_window(json, "five_hour", &out->five_hour) && parse_window(json, "weekly", &out->weekly);
}

bool usage_json_parse(const char *json, size_t len, usage_snapshot_t *out) {
    static const char *const provider_ids[USAGE_PROVIDER_MAX] = { "codex", "claude", "antigravity" };
    if (!json || !out || len == 0 || len >= USAGE_JSON_MAX || memchr(json, '\0', len)) return false;

    char text[USAGE_JSON_MAX];
    memcpy(text, json, len);
    text[len] = '\0';
    usage_snapshot_t parsed = {0};
    double version;
    if (!home_json_valid(text) || !home_json_number(text, "schema_version", &version) || version != 1 ||
        !epoch(text, "generated_at", 1, &parsed.generated_at)) {
        return false;
    }

    int count = home_json_array_count(text, "providers");
    if (count < 0 || count > USAGE_PROVIDER_MAX) return false;
    size_t next_id = 0;
    for (int i = 0; i < count; i++) {
        char path[24];
        snprintf(path, sizeof(path), "providers.%d", i);
        usage_provider_t *provider = &parsed.providers[i];
        if (!parse_provider(home_json_value(text, path), provider)) return false;
        while (next_id < USAGE_PROVIDER_MAX && strcmp(provider_ids[next_id], provider->id) != 0) next_id++;
        if (next_id == USAGE_PROVIDER_MAX) return false;
        next_id++;
    }
    parsed.provider_count = (size_t)count;
    *out = parsed;
    return true;
}
