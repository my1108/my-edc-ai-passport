#pragma once

#include <stdlib.h>

// Included by lv_assert.h after LVGL defines its default spin loop.
#undef LV_ASSERT_HANDLER
#define LV_ASSERT_HANDLER abort();
