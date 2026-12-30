// Hue Lights: main list. Sections HOME, ROOMS, LIGHTS (each only if it has
// rows). SELECT opens the detail card, long SELECT switches the row on/off.
// With nothing to show, a setup / status screen replaces the list.
#include "list_window.h"
#include "comm.h"
#include "detail_window.h"
#include "model.h"
#include "perf.h"
#include "toast.h"
#include "ui.h"

static Window *s_window;
static Layer *s_header;
static MenuLayer *s_menu;
static Layer *s_setup;

// Valid row indices grouped by kind, rebuilt on every refresh.
static uint8_t s_by_kind[KIND_COUNT][MAX_ROWS];
static uint8_t s_kind_len[KIND_COUNT];
static uint8_t s_section_kind[KIND_COUNT];
static uint8_t s_section_count;

static void rebuild_sections(void) {
  memset(s_kind_len, 0, sizeof(s_kind_len));
  int total = model_total();
  for (int i = 0; i < total; i++) {
    const Row *r = model_row(i);
    if (!r || r->kind >= KIND_COUNT) continue;
    if (s_kind_len[r->kind] < MAX_ROWS) s_by_kind[r->kind][s_kind_len[r->kind]++] = (uint8_t)i;
  }
  s_section_count = 0;
  for (int k = 0; k < KIND_COUNT; k++) {
    if (s_kind_len[k] > 0) s_section_kind[s_section_count++] = (uint8_t)k;
  }
}

static const Row *row_at(MenuIndex *index, int *model_index) {
  if (index->section >= s_section_count) return NULL;
  int kind = s_section_kind[index->section];
  if (index->row >= s_kind_len[kind]) return NULL;
  int i = s_by_kind[kind][index->row];
  if (model_index) *model_index = i;
  return model_row(i);
}

// ---------------------------------------------------------------- menu callbacks

static uint16_t num_sections(MenuLayer *menu, void *ctx) {
  return s_section_count > 0 ? s_section_count : 1;
}

static uint16_t num_rows(MenuLayer *menu, uint16_t section, void *ctx) {
  if (section >= s_section_count) return 0;
  return s_kind_len[s_section_kind[section]];
}

static int16_t header_height(MenuLayer *menu, uint16_t section, void *ctx) {
  return section < s_section_count ? 22 : 0;
}

static int16_t cell_height(MenuLayer *menu, MenuIndex *index, void *ctx) {
  return 52;
}

static void draw_section(GContext *ctx, const Layer *cell, uint16_t section, void *data) {
  if (section >= s_section_count) return;
  static const char *const TITLES[KIND_COUNT] = { "HOME", "ROOMS", "LIGHTS" };
  GRect b = layer_get_bounds(cell);
  graphics_context_set_text_color(ctx, UI_DIM);
  graphics_draw_text(ctx, TITLES[s_section_kind[section]], ui_fonts()->section, GRect(8, 2, b.size.w - 16, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
}

static void draw_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *data) {
  const Row *r = row_at(index, NULL);
  if (!r) return;
  g_perf.row_draws++;
  perf_first_row_drawn();
  GRect b = layer_get_bounds(cell);
  bool hi = menu_cell_layer_is_highlighted(cell);
  const int radius = 16, inset = 6;
  ui_draw_badge(ctx, GPoint(inset + radius, b.size.h / 2), radius, r, hi);

  int x = inset + 2 * radius + 8;
  int w = b.size.w - x - 4;
  const UiFonts *f = ui_fonts();
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, r->name, f->name, GRect(x, b.size.h / 2 - 22, w, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  char status[24];
  ui_row_status(r, status, sizeof(status));
  graphics_context_set_text_color(ctx, ui_status_color(r, hi));
  graphics_draw_text(ctx, status, f->status, GRect(x, b.size.h / 2 - 1, w, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
}

static void select_click(MenuLayer *menu, MenuIndex *index, void *ctx) {
  const Row *r = row_at(index, NULL);
  if (r) detail_window_push(r->key);
}

static void select_long(MenuLayer *menu, MenuIndex *index, void *ctx) {
  const Row *r = row_at(index, NULL);
  if (!r) return;
  if (!(r->flags & FLAG_REACHABLE)) {
    toast_show("Light unreachable", true);
    return;
  }
  comm_send_action(r->key, OP_POWER, (r->flags & FLAG_ON) ? 0 : 1);
  vibes_short_pulse();
}

// ---------------------------------------------------------------- header + setup

static void header_draw(Layer *layer, GContext *ctx) {
  ui_draw_header(ctx, layer_get_bounds(layer), "HUE");
}

static void setup_texts(const char **title, const char **body) {
  switch (model_status()) {
    case STATUS_NO_PLUGIN:
      *title = "Set up Hue";
      *body = "Install the Hue plugin, press the bridge button, tap Pair in its settings";
      return;
    case STATUS_NOT_PAIRED:
      *title = "Pair your bridge";
      *body = "Press the bridge button, then tap Pair in the Hue plugin's settings";
      return;
    case STATUS_NO_PERMISSION:
      *title = "Allow access";
      *body = "In the Pebble app, let Hue Lights control your lights";
      return;
    case STATUS_NO_API:
      *title = "Update Pebble";
      *body = "Hue Lights needs Pebble app 2.0 or later";
      return;
    case STATUS_EMPTY:
      *title = "No lights";
      *body = "The Hue plugin found no lights or rooms";
      return;
    case STATUS_UNREACHABLE:
      *title = "Can't reach Hue";
      *body = "Is your phone on the same Wi-Fi as the bridge?";
      return;
    case STATUS_ERROR:
      *title = "Hue error";
      *body = "Couldn't read your lights. Trying again";
      return;
    default:
      *title = "Loading\xE2\x80\xA6";
      *body = "Waiting for the Hue plugin";
      return;
  }
}

static void setup_draw(Layer *layer, GContext *ctx) {
  GRect b = layer_get_unobstructed_bounds(layer);
  const UiFonts *f = ui_fonts();
  const char *title, *body;
  setup_texts(&title, &body);

  // A big "off" bulb as the illustration.
  Row bulb = { .key = 1, .kind = KIND_LIGHT, .flags = FLAG_REACHABLE, .bri = 0, .valid = 1 };
  int cy = b.origin.y + 44;
  ui_draw_badge(ctx, GPoint(b.size.w / 2, cy), 24, &bulb, false);

  GRect title_r = GRect(10, cy + 30, b.size.w - 20, 30);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, title, f->title, title_r, GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  int body_y = title_r.origin.y + 30;
  GRect body_r = GRect(12, body_y, b.size.w - 24, b.origin.y + b.size.h - body_y - 4);
  graphics_context_set_text_color(ctx, UI_DIM);
  graphics_draw_text(ctx, body, f->body, body_r, GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
}

// ---------------------------------------------------------------- layout

static void layout(void) {
  if (!s_window) return;
  Layer *root = window_get_root_layer(s_window);
  GRect area = layer_get_unobstructed_bounds(root);
  layer_set_frame(s_header, GRect(area.origin.x, area.origin.y, area.size.w, UI_HEADER_H));
  GRect body = GRect(area.origin.x, area.origin.y + UI_HEADER_H, area.size.w, area.size.h - UI_HEADER_H);
  layer_set_frame(menu_layer_get_layer(s_menu), body);
  layer_set_frame(s_setup, body);
}

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect b = layer_get_bounds(root);
  window_set_background_color(window, UI_BG);

  s_header = layer_create(GRect(0, 0, b.size.w, UI_HEADER_H));
  layer_set_update_proc(s_header, header_draw);

  s_menu = menu_layer_create(GRect(0, UI_HEADER_H, b.size.w, b.size.h - UI_HEADER_H));
  menu_layer_set_callbacks(s_menu, NULL, (MenuLayerCallbacks){
    .get_num_sections = num_sections,
    .get_num_rows = num_rows,
    .get_header_height = header_height,
    .get_cell_height = cell_height,
    .draw_header = draw_section,
    .draw_row = draw_row,
    .select_click = select_click,
    .select_long_click = select_long,
  });
  menu_layer_set_normal_colors(s_menu, UI_BG, GColorWhite);
  menu_layer_set_highlight_colors(s_menu, UI_HILITE, GColorWhite);
  menu_layer_set_click_config_onto_window(s_menu, window);
  layer_add_child(root, menu_layer_get_layer(s_menu));

  s_setup = layer_create(GRect(0, UI_HEADER_H, b.size.w, b.size.h - UI_HEADER_H));
  layer_set_update_proc(s_setup, setup_draw);
  layer_add_child(root, s_setup);
  layer_add_child(root, s_header);

  layout();
  list_window_refresh(CHANGE_STRUCTURE | CHANGE_STATUS | CHANGE_HEADER);
}

static void window_unload(Window *window) {
  toast_detach_from(window);
  layer_destroy(s_header);
  s_header = NULL;
  menu_layer_destroy(s_menu);
  s_menu = NULL;
  layer_destroy(s_setup);
  s_setup = NULL;
}

void list_window_push(void) {
  if (!s_window) {
    s_window = window_create();
    window_set_window_handlers(s_window, (WindowHandlers){ .load = window_load, .unload = window_unload });
  }
  window_stack_push(s_window, true);
}

void list_window_destroy(void) {
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}

void list_window_refresh(int change) {
  if (!s_menu || !change) return;
  if (change & (CHANGE_STRUCTURE | CHANGE_STATUS)) {
    rebuild_sections();
    bool setup = model_shows_setup() || s_section_count == 0;
    layer_set_hidden(menu_layer_get_layer(s_menu), setup);
    layer_set_hidden(s_setup, !setup);
    if (change & CHANGE_STRUCTURE) {
      menu_layer_reload_data(s_menu);
      g_perf.reloads++;
    }
    if (setup) layer_mark_dirty(s_setup);
  }
  if ((change & CHANGE_ROWS) && !layer_get_hidden(menu_layer_get_layer(s_menu))) {
    layer_mark_dirty(menu_layer_get_layer(s_menu));
    g_perf.repaints++;
  }
  if (change & (CHANGE_HEADER | CHANGE_STATUS)) layer_mark_dirty(s_header);
}

void list_window_tick(void) {
  if (s_header) layer_mark_dirty(s_header);
}

void list_window_relayout(void) {
  if (s_menu) layout();
}
