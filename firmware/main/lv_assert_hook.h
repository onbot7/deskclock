#pragma once
/* Force-included into LVGL's sources (firmware/CMakeLists.txt). LVGL's
 * default assert handler is `while(1);`: a failed allocation froze the
 * screen mid-frame with no crash, no core dump and no restart (seen on the
 * music slide, 2026-11-29). Abort instead: the core dump says where, and
 * the clock restarts by itself. */
#include <stdlib.h>
#define LV_ASSERT_HANDLER abort();
