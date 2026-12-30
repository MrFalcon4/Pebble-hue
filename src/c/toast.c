#include "toast.h"
#include "protocol.h"
#include "ui.h"

#define TOAST_MS 2500
#define TOAST_H 30

static Layer *s_layer;
static Window *s_host;
static AppTimer *s_timer;
static char s_text[TOAST_BYTES];
static bool s_error;

static void draw(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, s_error ? UI_ERROR : GColorDarkGray);
  graphics_fill_rect(ctx, b, 6, GCornersTop);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, s_text, ui_fonts()->name, GRect(6, 3, b.size.w - 12, b.size.h - 4),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
}

static void hide(void *data) {
  s_timer = NULL;
  if (s_layer) layer_set_hidden(s_layer, true);
}

void toast_init(void) {
  s_layer = layer_create(GRect(0, 0, 10, TOAST_H));
  layer_set_update_proc(s_layer, draw);
  layer_set_hidden(s_layer, true);
}

void toast_deinit(void) {
  if (s_timer) { app_timer_cancel(s_timer); s_timer = NULL; }
  if (s_layer) {
    layer_remove_from_parent(s_layer);
    layer_destroy(s_layer);
    s_layer = NULL;
  }
  s_host = NULL;
}

void toast_show(const char *text, bool error) {
  Window *top = window_stack_get_top_window();
  if (!s_layer || !top || !text) return;
  strncpy(s_text, text, sizeof(s_text) - 1);
  s_text[sizeof(s_text) - 1] = '\0';
  s_error = error;
  Layer *root = window_get_root_layer(top);
  GRect area = layer_get_unobstructed_bounds(root);
  layer_remove_from_parent(s_layer);
  layer_set_frame(s_layer, GRect(area.origin.x, area.origin.y + area.size.h - TOAST_H, area.size.w, TOAST_H));
  layer_add_child(root, s_layer);
  s_host = top;
  layer_set_hidden(s_layer, false);
  layer_mark_dirty(s_layer);
  if (s_timer) app_timer_reschedule(s_timer, TOAST_MS);
  else s_timer = app_timer_register(TOAST_MS, hide, NULL);
  if (error) vibes_double_pulse();
}

void toast_detach_from(Window *window) {
  if (s_layer && s_host == window) {
    layer_remove_from_parent(s_layer);
    layer_set_hidden(s_layer, true);
    s_host = NULL;
  }
}
