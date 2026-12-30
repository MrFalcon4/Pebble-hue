// Hue Lights: full-screen brightness. UP/DOWN change it in 10% steps; it is
// sent 700 ms after the last change, or at once on SELECT / BACK. 0% is off.
// On touch hardware: drag up/down to change, tap to send and close, swipe
// right to send and go back.
#include "level_window.h"
#include "comm.h"
#include "level_logic.h"
#include "model.h"
#include "perf.h"
#include "toast.h"
#include "ui.h"

static Window *s_window;
static Layer *s_canvas;
static AppTimer *s_timer;
static Level s_level;
static int32_t s_key;

static void send_now(void) {
  if (s_timer) {
    app_timer_cancel(s_timer);
    s_timer = NULL;
  }
  if (level_take_pending(&s_level)) {
    APP_LOG(APP_LOG_LEVEL_INFO, "level: send %d%%", s_level.value);
    perf_mark("level send");
    comm_send_action(s_key, OP_BRIGHTNESS, s_level.value);
  }
}

static void timer_fired(void *data) {
  s_timer = NULL;
  send_now();
}

static void changed(void) {
  perf_mark("level step");
  if (s_timer) app_timer_reschedule(s_timer, LEVEL_DEBOUNCE_MS);
  else s_timer = app_timer_register(LEVEL_DEBOUNCE_MS, timer_fired, NULL);
  if (s_canvas) layer_mark_dirty(s_canvas);
}

static void close_window(void) {
  send_now();
  if (s_window) window_stack_remove(s_window, true);
}

static void triangle(GContext *ctx, GPoint tip, int dir) {
  GPoint pts[3] = { tip, GPoint(tip.x - 6, tip.y + 7 * dir), GPoint(tip.x + 6, tip.y + 7 * dir) };
  GPathInfo info = { .num_points = 3, .points = pts };
  GPath *path = gpath_create(&info);
  if (!path) return;
  gpath_draw_filled(ctx, path);
  gpath_destroy(path);
}

static void canvas_draw(Layer *layer, GContext *ctx) {
  GRect b = layer_get_unobstructed_bounds(layer);
  const UiFonts *f = ui_fonts();
  int cy = b.origin.y + b.size.h / 2;
  int v = s_level.value;
  int idx = model_index_of_key(s_key);
  const Row *r = idx < 0 ? NULL : model_row(idx);

  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, "Brightness", f->name, GRect(0, cy - 62, b.size.w, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  char big[8];
  if (v == 0) snprintf(big, sizeof(big), "Off");
  else snprintf(big, sizeof(big), "%d%%", v);
  graphics_context_set_text_color(ctx, v == 0 ? UI_DIM : GColorWhite);
  graphics_draw_text(ctx, big, f->big, GRect(0, cy - 38, b.size.w, 50),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

  GRect bar = GRect(24, cy + 24, b.size.w - 48, 10);
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  graphics_fill_rect(ctx, bar, 5, GCornersAll);
  if (v > 0) {
    int w = bar.size.w * v / 100;
    if (w < 10) w = 10;
    graphics_context_set_fill_color(ctx, UI_ACCENT);
    graphics_fill_rect(ctx, GRect(bar.origin.x, bar.origin.y, w, bar.size.h), 5, GCornersAll);
  }

  if (r) {
    graphics_context_set_text_color(ctx, UI_DIM);
    graphics_draw_text(ctx, r->name, f->status, GRect(16, cy + 40, b.size.w - 32, 18),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  }

  // UP / DOWN hints next to the buttons; dim at the ends of the range.
  int ax = b.size.w - 10;
  graphics_context_set_fill_color(ctx, v < LEVEL_MAX ? GColorWhite : GColorDarkGray);
  triangle(ctx, GPoint(ax, b.origin.y + 44), 1);
  graphics_context_set_fill_color(ctx, v > LEVEL_MIN ? GColorWhite : GColorDarkGray);
  triangle(ctx, GPoint(ax, b.origin.y + b.size.h - 44), -1);
}

static void up_click(ClickRecognizerRef rec, void *ctx) { if (level_step(&s_level, 1)) changed(); }
static void down_click(ClickRecognizerRef rec, void *ctx) { if (level_step(&s_level, -1)) changed(); }
static void select_click(ClickRecognizerRef rec, void *ctx) { close_window(); }
static void back_click(ClickRecognizerRef rec, void *ctx) { close_window(); }

static void click_config(void *ctx) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 150, up_click);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 150, down_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
  window_single_click_subscribe(BUTTON_ID_BACK, back_click);
}

#ifdef PBL_TOUCH
static void pan_event(const Recognizer *recognizer, RecognizerEvent event) {
  switch (event) {
    case RecognizerEvent_Started:
      level_drag_begin(&s_level);
      break;
    case RecognizerEvent_Updated:
    case RecognizerEvent_Completed:
      if (level_drag_update(&s_level, pan_recognizer_get_delta_since_start(recognizer).y)) changed();
      break;
    default:
      break;
  }
}

// Closing frees the recognizer whose callback is running, so close from a timer.
static void close_soon(void *data) { close_window(); }

static void tap_or_swipe_event(const Recognizer *recognizer, RecognizerEvent event) {
  if (event == RecognizerEvent_Completed) app_timer_register(0, close_soon, NULL);
}
#endif

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  window_set_background_color(window, UI_BG);
  s_canvas = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_canvas, canvas_draw);
  layer_add_child(root, s_canvas);
#ifdef PBL_TOUCH
  // The window owns attached recognizers and frees them when it unloads.
  window_set_touch_bridge_disabled(window, true);
  window_attach_recognizer(window, pan_recognizer_create(pan_event, NULL, PanAxis_Vertical));
  window_attach_recognizer(window, tap_recognizer_create(tap_or_swipe_event, NULL));
  window_attach_recognizer(window, swipe_recognizer_create(tap_or_swipe_event, NULL, SwipeDirection_Right));
#endif
}

static void window_unload(Window *window) {
  send_now();
  toast_detach_from(window);
  layer_destroy(s_canvas);
  s_canvas = NULL;
}

void level_window_push(int32_t key) {
  int i = model_index_of_key(key);
  const Row *r = i < 0 ? NULL : model_row(i);
  if (!r) return;
  s_key = key;
  level_init(&s_level, (r->flags & FLAG_ON) ? r->bri : 0);
  if (!s_window) {
    s_window = window_create();
    window_set_click_config_provider(s_window, click_config);
    window_set_window_handlers(s_window, (WindowHandlers){ .load = window_load, .unload = window_unload });
  }
  window_stack_push(s_window, true);
}

void level_window_close(void) {
  if (s_canvas) close_window();
}

void level_window_destroy(void) {
  if (s_timer) {
    app_timer_cancel(s_timer);
    s_timer = NULL;
  }
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}

void level_window_refresh(int change) {
  if (!s_canvas || !change) return;
  if (model_index_of_key(s_key) < 0) {
    close_window();
    return;
  }
  if (change & (CHANGE_ROWS | CHANGE_STRUCTURE)) layer_mark_dirty(s_canvas);
}
