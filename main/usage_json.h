#pragma once

#include "usage_model.h"

// The wire body must be smaller than this limit. No trailing NUL is required.
#define USAGE_JSON_MAX 2048

// Reads schema version 1. Leaves the previous snapshot intact on failure.
bool usage_json_parse(const char *json, size_t len, usage_snapshot_t *out);
