#include "usage_net.h"

#include <stdio.h>
#include <string.h>

#include "esp_http_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "home_net.h"
#include "home_store.h"
#include "setup_logic.h"
#include "usage_json.h"

#define POLL_INTERVAL_US (60LL * 1000000)
#define HTTP_TIMEOUT_MS 6000

static SemaphoreHandle_t s_lock;
static usage_status_t s_status;
static bool s_active;
static int64_t s_due_us;
static char s_address[USAGE_BRIDGE_ADDRESS_MAX + 1];
static unsigned s_address_version;

// Owned by the home_net worker.
static char s_body[USAGE_JSON_MAX];

void usage_get_status(usage_status_t *out) {
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        memset(out, 0, sizeof(*out));
        return;
    }
    *out = s_status;
    xSemaphoreGive(s_lock);
}

void usage_set_active(bool active) {
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = s_active != active;
    s_active = active;
    if (changed && active) s_due_us = 0;
    xSemaphoreGive(s_lock);
    if (changed) home_net_kick();
}

void usage_refresh_now(void) {
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_due_us = 0;
    xSemaphoreGive(s_lock);
    home_net_kick();
}

void usage_net_set_address(const char *address) {
    if (!s_lock || !setup_usage_address_valid(address)) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = strcmp(s_address, address) != 0;
    if (changed) {
        strlcpy(s_address, address, sizeof(s_address));
        s_address_version++;
        s_due_us = 0;
        memset(&s_status, 0, sizeof(s_status));
        s_status.configured = address[0] != '\0';
    }
    xSemaphoreGive(s_lock);
    if (changed) home_net_kick();
}

void usage_net_init(void) {
    if (s_lock) return;
    s_lock = xSemaphoreCreateMutex();
    char address[USAGE_BRIDGE_ADDRESS_MAX + 1];
    home_store_load_usage_address(address, sizeof(address));
    usage_net_set_address(address);
}

int64_t usage_net_due_us(void) {
    if (!s_lock) return INT64_MAX;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int64_t due = s_active && s_status.configured ? s_due_us : INT64_MAX;
    xSemaphoreGive(s_lock);
    return due;
}

void usage_net_offline(void) {
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_status.configured) {
        s_status.offline = true;
        s_due_us = 0;
    }
    xSemaphoreGive(s_lock);
}

static bool read_bridge(const char *address, usage_snapshot_t *out) {
    char url[USAGE_BRIDGE_ADDRESS_MAX + sizeof("http:///usage")];
    snprintf(url, sizeof(url), "http://%s/usage", address);
    esp_http_client_config_t config = {
        .url = url,
        .disable_auto_redirect = true,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .buffer_size = 512,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;

    size_t body_size = 0;
    if (esp_http_client_open(client, 0) == ESP_OK) {
        int64_t length = esp_http_client_fetch_headers(client);
        // The bridge sends an explicit Content-Length.
        if (length > 0 && length < USAGE_JSON_MAX && esp_http_client_get_status_code(client) == 200) {
            int received = esp_http_client_read_response(client, s_body, (int)length);
            if (received == length && esp_http_client_is_complete_data_received(client)) {
                body_size = (size_t)received;
            }
        }
        esp_http_client_close(client);
    }
    esp_http_client_cleanup(client);
    return body_size != 0 && usage_json_parse(s_body, body_size, out);
}

void usage_net_run(int64_t now_us) {
    if (!s_lock) return;
    char address[sizeof(s_address)];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_active || !s_status.configured || now_us < s_due_us) {
        xSemaphoreGive(s_lock);
        return;
    }
    memcpy(address, s_address, sizeof(address));
    unsigned version = s_address_version;
    s_due_us = now_us + POLL_INTERVAL_US;
    xSemaphoreGive(s_lock);

    usage_snapshot_t snapshot;
    bool ok = read_bridge(address, &snapshot);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (version == s_address_version && s_active) {
        s_status.offline = !ok;
        if (ok) {
            s_status.snapshot = snapshot;
            s_status.fetched = true;
        }
    }
    xSemaphoreGive(s_lock);
}
