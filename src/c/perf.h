// Hue Lights: cheap counters and timestamps so speed claims come from logs.
#pragma once
#include <pebble.h>

typedef struct {
  uint32_t changes;      // model change notifications with a non-zero mask
  uint32_t reloads;      // menu_layer_reload_data calls (structure changed)
  uint32_t repaints;     // layer_mark_dirty calls for content changes
  uint32_t skipped;      // inbound messages that changed nothing visible
  uint32_t row_draws;    // list cells drawn
} PerfCounters;

extern PerfCounters g_perf;

void perf_launch_start(void);        // first thing in main()
void perf_mark(const char *what);    // logs ms since launch
void perf_first_row_drawn(void);     // logs once, the first time a list row is painted
void perf_log_counters(void);
