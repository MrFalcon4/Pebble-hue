#include "perf.h"

PerfCounters g_perf;
static time_t s_start_s;
static uint16_t s_start_ms;
static bool s_first_row_logged;

// time_ms() seconds and milliseconds can disagree for up to a second in the
// emulator (the ms part wraps before the seconds tick over), which shows up as
// a negative delta. Such readings are corrected by one second and flagged.
static time_t s_last_s;
static uint16_t s_last_ms;

static int32_t since_start(bool *corrected) {
  time_t s;
  uint16_t ms;
  time_ms(&s, &ms);
  s_last_s = s;
  s_last_ms = ms;
  int32_t d = (int32_t)(s - s_start_s) * 1000 + (int32_t)ms - (int32_t)s_start_ms;
  *corrected = d < 0;
  if (d < 0) d += 1000;
  return d;
}

void perf_launch_start(void) { time_ms(&s_start_s, &s_start_ms); }

void perf_mark(const char *what) {
  bool corrected;
  int32_t d = since_start(&corrected);
  APP_LOG(APP_LOG_LEVEL_INFO, "perf: %s at +%ld ms%s [raw %ld.%03u -> %ld.%03u]", what, (long)d,
          corrected ? " (ms wrap corrected)" : "", (long)(s_start_s % 1000), (unsigned)s_start_ms,
          (long)(s_last_s % 1000), (unsigned)s_last_ms);
}

void perf_first_row_drawn(void) {
  if (s_first_row_logged) return;
  s_first_row_logged = true;
  perf_mark("first row drawn");
}

void perf_log_counters(void) {
  APP_LOG(APP_LOG_LEVEL_INFO, "perf: changes=%lu reloads=%lu repaints=%lu skipped=%lu row_draws=%lu",
          (unsigned long)g_perf.changes, (unsigned long)g_perf.reloads, (unsigned long)g_perf.repaints,
          (unsigned long)g_perf.skipped, (unsigned long)g_perf.row_draws);
}
