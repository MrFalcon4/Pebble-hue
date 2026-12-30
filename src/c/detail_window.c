// Hue Lights: one light, room or the whole home. A header with a big badge,
// the name and its state, then Power (SELECT switches it) and Brightness
// (SELECT opens the level screen).
#include "detail_window.h"
#include "comm.h"
#include "level_window.h"
#include "model.h"
#include "toast.h"
#include "ui.h"

enum { ROW_POWER, ROW_BRIGHTNESS };

static Window *s_window;
static MenuLayer *s_menu;
static int32_t s_key;

static const Row *current(void) {
  int i = model_index_of_key(s_key);
  return i < 0 ? NULL : model_row(i);
}

static int row_count(void) {
  const Row *r = current();
  if (!r) return 0;
  return (r->flags & FLAG_HAS_BRI) ? 2 : 1;
}

static uint16_t num_rows(MenuLayer *m, uint16_t section, void *ctx) { return (uint16_t)row_count(); }
static int16_t header_height(MenuLayer *m, uint16_t section, void *ctx) { return 80; }
static int16_t cell_height(MenuLayer *m, MenuIndex *index, void *ctx) { return 50; }

static void draw_header(GContext *ctx, const Layer *cell, uint16_t section, void *data) {
  const Row *r = current();
  if (!r) return;
  GRect b = layer_get_bounds(cell);
  const UiFonts *f = ui_fonts();
  ui_draw_state_badge(ctx, GRect(0, 2, b.size.w - 6, 18));
  ui_draw_badge(ctx, GPoint(30, 46), 22, r, false);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, r->name, f->name, GRect(60, 20, b.size.w - 64, 44),
                     GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
  char status[24], line[40];
  ui_row_status(r, status, sizeof(status));
  snprintf(line, sizeof(line), "%s \xC2\xB7 %s", ui_kind_label(r->kind), status);
  graphics_context_set_text_color(ctx, ui_status_color(r, false));
  graphics_draw_text(ctx, line, f->status, GRect(60, 60, b.size.w - 64, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
}

// A little switch on the right of the Power row.
static void draw_switch(GContext *ctx, GRect b, bool on, bool enabled) {
  GRect track = GRect(b.size.w - 46, b.size.h / 2 - 9, 36, 18);
  graphics_context_set_fill_color(ctx, !enabled ? GColorDarkGray : on ? UI_ACCENT : GColorBlack);
  graphics_fill_rect(ctx, track, 9, GCornersAll);
  graphics_context_set_stroke_color(ctx, enabled ? GColorWhite : GColorLightGray);
  graphics_draw_round_rect(ctx, track, 9);
  int kx = on ? track.origin.x + track.size.w - 9 : track.origin.x + 9;
  graphics_context_set_fill_color(ctx, on ? GColorBlack : GColorWhite);
  graphics_fill_circle(ctx, GPoint(kx, track.origin.y + 9), 6);
}

// A short level bar on the right of the Brightness row.
static void draw_mini_bar(GContext *ctx, GRect b, int pct) {
  GRect bar = GRect(b.size.w - 56, b.size.h / 2 - 3, 46, 6);
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, bar, 3, GCornersAll);
  if (pct > 0) {
    graphics_context_set_fill_color(ctx, UI_ACCENT);
    graphics_fill_rect(ctx, GRect(bar.origin.x, bar.origin.y, bar.size.w * pct / 100 < 6 ? 6 : bar.size.w * pct / 100, 6),
                       3, GCornersAll);
  }
  graphics_context_set_stroke_color(ctx, GColorLightGray);
  graphics_draw_round_rect(ctx, bar, 3);
}

static void draw_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *data) {
  const Row *r = current();
  if (!r) return;
  GRect b = layer_get_bounds(cell);
  const UiFonts *f = ui_fonts();
  bool on = r->flags & FLAG_ON;
  bool reachable = r->flags & FLAG_REACHABLE;
  char value[16];
  const char *title;
  if (index->row == ROW_POWER) {
    title = "Power";
    snprintf(value, sizeof(value), "%s", !reachable ? "Unreachable" : on ? "On" : "Off");
  } else {
    title = "Brightness";
    if (on) snprintf(value, sizeof(value), "%u%%", (unsigned)r->bri);
    else snprintf(value, sizeof(value), "Off");
  }
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, title, f->name, GRect(10, 4, b.size.w - 70, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  graphics_context_set_text_color(ctx, menu_cell_layer_is_highlighted(cell) ? GColorWhite : UI_DIM);
  graphics_draw_text(ctx, value, f->status, GRect(10, 25, b.size.w - 70, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  if (index->row == ROW_POWER) draw_switch(ctx, b, on && reachable, reachable);
  else draw_mini_bar(ctx, b, on ? r->bri : 0);
}

static void select_click(MenuLayer *m, MenuIndex *index, void *ctx) {
  const Row *r = current();
  if (!r) return;
  if (!(r->flags & FLAG_REACHABLE)) {
    toast_show("Light unreachable", true);
    return;
  }
  if (index->row == ROW_POWER) {
    comm_send_action(r->key, OP_POWER, (r->flags & FLAG_ON) ? 0 : 1);
  } else {
    level_window_push(r->key);
  }
}

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  window_set_background_color(window, UI_BG);
  s_menu = menu_layer_create(layer_get_unobstructed_bounds(root));
  menu_layer_set_callbacks(s_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = num_rows,
    .get_header_height = header_height,
    .get_cell_height = cell_height,
    .draw_header = draw_header,
    .draw_row = draw_row,
    .select_click = select_click,
  });
  menu_layer_set_normal_colors(s_menu, UI_BG, GColorWhite);
  menu_layer_set_highlight_colors(s_menu, UI_HILITE, GColorWhite);
  menu_layer_set_click_config_onto_window(s_menu, window);
  layer_add_child(root, menu_layer_get_layer(s_menu));
}

static void window_unload(Window *window) {
  toast_detach_from(window);
  menu_layer_destroy(s_menu);
  s_menu = NULL;
}

void detail_window_push(int32_t key) {
  if (model_index_of_key(key) < 0) return;
  s_key = key;
  if (!s_window) {
    s_window = window_create();
    window_set_window_handlers(s_window, (WindowHandlers){ .load = window_load, .unload = window_unload });
  }
  window_stack_push(s_window, true);
}

void detail_window_destroy(void) {
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}

void detail_window_refresh(int change) {
  if (!s_menu || !change) return;
  if (!current() || model_shows_setup()) {
    // It's gone from the bridge, or setup is needed: back to the list.
    level_window_close();
    window_stack_remove(s_window, true);
    return;
  }
  if (change & (CHANGE_ROWS | CHANGE_STRUCTURE | CHANGE_HEADER)) layer_mark_dirty(menu_layer_get_layer(s_menu));
}

void detail_window_tick(void) {
  if (s_menu) layer_mark_dirty(menu_layer_get_layer(s_menu));
}

void detail_window_relayout(void) {
  if (!s_menu) return;
  layer_set_frame(menu_layer_get_layer(s_menu), layer_get_unobstructed_bounds(window_get_root_layer(s_window)));
}
