#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "usage_json.h"

static const char valid[] =
    "{\"schema_version\":1,\"generated_at\":1795880000,\"providers\":["
    "{\"id\":\"codex\",\"name\":\"Codex\",\"ok\":true,\"error\":null,\"updated_at\":1795879000,"
    "\"five_hour\":{\"used_percent\":16.5,\"resets_at\":1795887417},"
    "\"weekly\":{\"used_percent\":18,\"resets_at\":1796137903}},"
    "{\"id\":\"claude\",\"name\":\"Claude Code\",\"ok\":true,\"error\":null,\"updated_at\":1795879001,"
    "\"five_hour\":null,\"weekly\":{\"used_percent\":0,\"resets_at\":1796137903}},"
    "{\"id\":\"antigravity\",\"name\":\"Antigravity\",\"ok\":false,\"error\":\"no data\",\"updated_at\":null,"
    "\"five_hour\":null,\"weekly\":null}]}";

static void test_valid(void) {
    usage_snapshot_t snapshot;
    char no_terminator[sizeof(valid) - 1];
    memcpy(no_terminator, valid, sizeof(no_terminator));
    assert(usage_json_parse(no_terminator, sizeof(no_terminator), &snapshot));
    assert(snapshot.generated_at == 1795880000 && snapshot.provider_count == 3);

    const usage_provider_t *codex = &snapshot.providers[0];
    assert(strcmp(codex->id, "codex") == 0 && strcmp(codex->name, "Codex") == 0);
    assert(codex->ok && codex->updated_at == 1795879000 && !codex->error[0]);
    assert(codex->five_hour.available && codex->five_hour.used_percent == 16.5f);
    assert(codex->five_hour.resets_at == 1795887417);
    assert(codex->weekly.available && codex->weekly.used_percent == 18.f);

    const usage_provider_t *claude = &snapshot.providers[1];
    assert(claude->ok && !claude->five_hour.available && claude->weekly.available);
    assert(claude->weekly.used_percent == 0.f);

    const usage_provider_t *antigravity = &snapshot.providers[2];
    assert(!antigravity->ok && strcmp(antigravity->error, "no data") == 0);
    assert(antigravity->updated_at == 0 && !antigravity->five_hour.available && !antigravity->weekly.available);
}

static void reject(const char *text, size_t size) {
    usage_snapshot_t snapshot = { .generated_at = 123, .provider_count = 2 };
    assert(!usage_json_parse(text, size, &snapshot));
    assert(snapshot.generated_at == 123 && snapshot.provider_count == 2);
}

static void test_unknown_reset(void) {
    static const char data[] =
        "{\"schema_version\":1,\"generated_at\":1795880000,\"providers\":["
        "{\"id\":\"antigravity\",\"name\":\"Antigravity\",\"ok\":true,\"error\":null,"
        "\"updated_at\":1795879000,\"five_hour\":null,"
        "\"weekly\":{\"used_percent\":25,\"resets_at\":0}}]}";
    usage_snapshot_t snapshot;
    assert(usage_json_parse(data, sizeof(data) - 1, &snapshot));
    assert(snapshot.provider_count == 1);
    const usage_window_t *weekly = &snapshot.providers[0].weekly;
    assert(weekly->available && weekly->used_percent == 25.f && weekly->resets_at == 0);
}

static void test_invalid(void) {
    static const char *const invalid[] = {
        "",
        "null",
        "{\"schema_version\":1,\"generated_at\":0,\"providers\":[]}",
        "{\"schema_version\":2,\"generated_at\":1,\"providers\":[]}",
        "{\"schema_version\":1,\"generated_at\":1.5,\"providers\":[]}",
        "{\"schema_version\":1,\"generated_at\":1e999,\"providers\":[]}",
        "{\"schema_version\":1,\"generated_at\":01,\"providers\":[]}",
        "{\"schema_version\":1,\"generated_at\":1,\"providers\":{}}",
        "{\"schema_version\":1,\"generated_at\":1,\"providers\":[{},{},{},{}]}",
        "{\"schema_version\":1,\"generated_at\":1,\"providers\":[]}{ }",
        "{\"schema_version\":1,\"generated_at\":1,\"providers\":[],\"unknown\":truth}",
        "{\"schema_version\":1,\"generated_at\":1,\"providers\":[],\"unknown\":\"\\q\"}",
        "{\"schema_version\":1,\"generated_at\":1,\"providers\":[{\"id\":\"codex\",\"name\":\"Codex\","
        "\"ok\":true,\"error\":null,\"updated_at\":null,\"five_hour\":null}]}",
        "{\"schema_version\":1,\"generated_at\":1,\"providers\":[{\"id\":\"codex\",\"name\":\"Codex\","
        "\"ok\":true,\"error\":null,\"updated_at\":null,\"five_hour\":null,"
        "\"weekly\":{\"used_percent\":101,\"resets_at\":123}}]}",
        "{\"schema_version\":1,\"generated_at\":1,\"providers\":[{\"id\":\"antigravity\",\"name\":\"Antigravity\","
        "\"ok\":true,\"error\":null,\"updated_at\":1,\"five_hour\":null,"
        "\"weekly\":{\"used_percent\":25,\"resets_at\":-1}}]}",
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        reject(invalid[i], strlen(invalid[i]));
    }
    reject(valid, sizeof(valid) - 2);
    reject(valid, sizeof(valid));

    char padded[USAGE_JSON_MAX];
    memset(padded, ' ', sizeof(padded));
    memcpy(padded, valid, sizeof(valid) - 1);
    usage_snapshot_t snapshot;
    assert(usage_json_parse(padded, sizeof(padded) - 1, &snapshot));
    reject(padded, sizeof(padded));
}

int main(void) {
    test_valid();
    test_unknown_reset();
    test_invalid();
    puts("usage JSON tests: PASS");
    return 0;
}
