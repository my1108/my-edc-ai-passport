// AI Usage bridge contract. Times are Unix seconds UTC (0 means unknown).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USAGE_PROVIDER_MAX 3
#define USAGE_BRIDGE_ADDRESS_MAX 128

typedef struct {
    bool available;
    float used_percent;
    int64_t resets_at;
} usage_window_t;

typedef struct {
    char id[16];
    char name[24];
    bool ok;
    char error[64];
    int64_t updated_at;
    usage_window_t five_hour;
    usage_window_t weekly;
} usage_provider_t;

typedef struct {
    int64_t generated_at;
    size_t provider_count;
    usage_provider_t providers[USAGE_PROVIDER_MAX];
} usage_snapshot_t;
