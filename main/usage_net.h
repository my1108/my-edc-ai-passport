#pragma once

#include "usage_model.h"

typedef struct {
    bool configured;
    bool fetched;
    bool offline;
    usage_snapshot_t snapshot;
} usage_status_t;

// Any task. Calls update state or wake the worker without doing network I/O.
void usage_get_status(usage_status_t *out);
void usage_set_active(bool active);
void usage_refresh_now(void);
void usage_net_set_address(const char *address);

// home_net worker lifecycle. The worker never accesses UI objects.
void usage_net_init(void);
int64_t usage_net_due_us(void);
void usage_net_run(int64_t now_us);
void usage_net_offline(void);
