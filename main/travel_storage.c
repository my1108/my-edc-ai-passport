// main/travel_storage.c - see travel_storage.h.
#include "travel_storage.h"

#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#define PARTITION "travel"
#define NS        "trip"

static const char *TAG = "travel_store";

bool travel_storage_init(void) {
    esp_err_t err = nvs_flash_init_partition(PARTITION);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        // Unformatted or incompatible. Only the itinerary lives here and it can
        // be synced again, so start clean rather than stay without storage.
        ESP_LOGW(TAG, "formatting the '%s' partition (%s)", PARTITION, esp_err_to_name(err));
        err = nvs_flash_erase_partition(PARTITION);
        if (err == ESP_OK) err = nvs_flash_init_partition(PARTITION);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "itinerary storage unavailable: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

static int store_get(const char *key, void *buf, size_t cap) {
    nvs_handle_t h;
    esp_err_t err = nvs_open_from_partition(PARTITION, NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return 0;   // namespace not created yet
    if (err != ESP_OK) return -1;
    size_t len = 0;
    err = nvs_get_blob(h, key, NULL, &len);
    if (err == ESP_OK && buf) {
        err = len <= cap ? nvs_get_blob(h, key, buf, &len) : ESP_ERR_NVS_INVALID_LENGTH;
    }
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return 0;
    return err == ESP_OK ? (int)len : -1;
}

static bool store_put(const char *key, const void *data, size_t len) {
    nvs_handle_t h;
    esp_err_t err = nvs_open_from_partition(PARTITION, NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return false;
    err = nvs_set_blob(h, key, data, len);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) ESP_LOGE(TAG, "write %s (%u bytes) failed: %s", key, (unsigned)len, esp_err_to_name(err));
    return err == ESP_OK;
}

static bool store_del(const char *key) {
    nvs_handle_t h;
    esp_err_t err = nvs_open_from_partition(PARTITION, NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return false;
    err = nvs_erase_key(h, key);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}

const travel_store_t *travel_storage(void) {
    static const travel_store_t STORE = { .get = store_get, .put = store_put, .del = store_del };
    return &STORE;
}
