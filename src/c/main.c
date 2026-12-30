// Hue Lights: control Philips Hue lights through the Pebble team's Hue plugin.
// PKJS reads the plugin's home/* sources and invokes its actions; this side
// shows home, rooms and lights and sends what the user changes.
#include <pebble.h>
#include "comm.h"
#include "detail_window.h"
#include "level_window.h"
#include "list_window.h"
#include "model.h"
#include "perf.h"
#include "toast.h"

static void on_model_changed(int change) {
  g_perf.changes++;
  list_window_refresh(change);
  detail_window_refresh(change);
  level_window_refresh(change);
}

static void on_toast(const char *text, bool error) {
  toast_show(text, error);
}

static bool s_was_stale;

static void minute_tick(struct tm *tick_time, TimeUnits changed) {
  // The header shows the clock or "STALE Nm", so it repaints once a minute; nothing else does.
  bool stale = model_is_stale(time(NULL));
  if (stale != s_was_stale) {
    s_was_stale = stale;
    APP_LOG(APP_LOG_LEVEL_INFO, "stale: %s", stale ? "yes" : "no");
  }
  list_window_tick();
  detail_window_tick();
}

static void unobstructed_change(AnimationProgress progress, void *context) {
  list_window_relayout();
  detail_window_relayout();
}

static void log_heap(const char *when) {
  APP_LOG(APP_LOG_LEVEL_INFO, "heap %s: used=%u free=%u", when,
          (unsigned)heap_bytes_used(), (unsigned)heap_bytes_free());
}

static void init(void) {
  model_init();
  perf_mark(model_has_rows() ? "snapshot loaded" : "no snapshot");
  toast_init();
#ifdef PBL_TOUCH
  // Third-party apps get no touch navigation unless they opt in.
  app_touch_navigation_enable(true);
#endif
  list_window_push();
  comm_init(on_model_changed, on_toast);
  tick_timer_service_subscribe(MINUTE_UNIT, minute_tick);
  unobstructed_area_service_subscribe((UnobstructedAreaHandlers){ .change = unobstructed_change }, NULL);
  perf_mark("init done");
  log_heap("after init");
}

static void deinit(void) {
  perf_log_counters();
  log_heap("before deinit");
  unobstructed_area_service_unsubscribe();
  tick_timer_service_unsubscribe();
  comm_deinit();
  window_stack_pop_all(false);
  level_window_destroy();
  detail_window_destroy();
  list_window_destroy();
  toast_deinit();
  model_deinit();
}

int main(void) {
  perf_launch_start();
  init();
  app_event_loop();
  deinit();
}
