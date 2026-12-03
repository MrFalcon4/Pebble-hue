#include "ui.h"

static UiFonts s_fonts;
static bool s_fonts_loaded;

const UiFonts *ui_fonts(void) {
  if (!s_fonts_loaded) {
    s_fonts.name = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    s_fonts.status = fonts_get_system_font(FONT_KEY_GOTHIC_14);
    s_fonts.section = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
    s_fonts.title = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
    s_fonts.body = fonts_get_system_font(FONT_KEY_GOTHIC_18);
    s_fonts.big = fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD);
    s_fonts_loaded = true;
  }
  return &s_fonts;
}

void ui_row_status(const Row *row, char *buf, size_t size) {
  if (!(row->flags & FLAG_REACHABLE)) {
    snprintf(buf, size, "Unreachable");
  } else if (!(row->flags & FLAG_ON)) {
    snprintf(buf, size, "Off");
  } else if (row->flags & FLAG_HAS_BRI) {
    snprintf(buf, size, "On \xC2\xB7 %u%%", (unsigned)row->bri);
  } else {
    snprintf(buf, size, "On");
  }
}

const char *ui_kind_label(uint8_t kind) {
  switch (kind) {
    case KIND_HOME: return "Home";
    case KIND_ROOM: return "Room";
    default: return "Light";
  }
}

GColor ui_status_color(const Row *row, bool highlighted) {
  if (!(row->flags & FLAG_REACHABLE)) return highlighted ? UI_DIM : GColorDarkGray;
  if (row->flags & FLAG_ON) return UI_ACCENT;
  return UI_DIM;
}

// Glyph coordinates are designed for radius 16 and scaled.
static GPoint s_c;
static int s_r;

static GPoint pt(int x, int y) { return GPoint(s_c.x + x * s_r / 16, s_c.y + y * s_r / 16); }
static int sc(int v) { int s = v * s_r / 16; return s < 1 ? 1 : s; }

static void glyph_bulb(GContext *ctx, bool on) {
  graphics_draw_circle(ctx, pt(0, -3), sc(6));
  if (on) graphics_fill_circle(ctx, pt(0, -3), sc(3));
  graphics_draw_line(ctx, pt(-3, 5), pt(3, 5));
  graphics_draw_line(ctx, pt(-2, 8), pt(2, 8));
}

static void glyph_room(GContext *ctx, bool on) {
  // A floor plan: outline with an inner wall and a lamp dot.
  GPoint a = pt(-8, -7), b = pt(8, 7);
  graphics_draw_round_rect(ctx, GRect(a.x, a.y, b.x - a.x, b.y - a.y), sc(2));
  graphics_draw_line(ctx, pt(1, -7), pt(1, -1));
  if (on) graphics_fill_circle(ctx, pt(-3, 2), sc(2));
  else graphics_draw_circle(ctx, pt(-3, 2), sc(2));
}

static void glyph_home(GContext *ctx, bool on) {
  graphics_draw_line(ctx, pt(-9, -1), pt(0, -9));
  graphics_draw_line(ctx, pt(0, -9), pt(9, -1));
  GPoint a = pt(-6, -2), b = pt(6, 8);
  graphics_draw_rect(ctx, GRect(a.x, a.y, b.x - a.x + 1, b.y - a.y + 1));
  if (on) graphics_fill_circle(ctx, pt(0, 3), sc(2));
}

void ui_draw_badge(GContext *ctx, GPoint center, int radius, const Row *row, bool highlighted) {
  s_c = center;
  s_r = radius;
  bool reachable = row->flags & FLAG_REACHABLE;
  bool on = reachable && (row->flags & FLAG_ON);
  graphics_context_set_fill_color(ctx, on ? UI_ACCENT : highlighted ? GColorBlack : GColorDarkGray);
  graphics_fill_circle(ctx, center, radius);
  GColor glyph = on ? GColorBlack : reachable ? GColorWhite : GColorLightGray;
  graphics_context_set_stroke_color(ctx, glyph);
  graphics_context_set_fill_color(ctx, glyph);
  graphics_context_set_stroke_width(ctx, sc(2) | 1);
  switch (row->kind) {
    case KIND_HOME: glyph_home(ctx, on); break;
    case KIND_ROOM: glyph_room(ctx, on); break;
    default: glyph_bulb(ctx, on); break;
  }
  if (!reachable) {
    // Diagonal strike for an unreachable light.
    graphics_draw_line(ctx, pt(-9, 9), pt(9, -9));
  }
  graphics_context_set_stroke_width(ctx, 1);
}

bool ui_draw_state_badge(GContext *ctx, GRect area) {
  time_t now = time(NULL);
  char text[16];
  GColor fill;
  if (!model_is_connected()) {
    snprintf(text, sizeof(text), "NO PHONE");
    fill = UI_ERROR;
  } else if (model_is_stale(now)) {
    int m = model_age_minutes(now);
    if (m <= 0) snprintf(text, sizeof(text), "STALE");
    else if (m < 60) snprintf(text, sizeof(text), "STALE %dm", m);
    else snprintf(text, sizeof(text), "STALE %dh", m / 60 > 99 ? 99 : m / 60);
    fill = UI_STALE;
  } else if (model_is_sample() && model_has_rows()) {
    snprintf(text, sizeof(text), "SAMPLE");
    fill = UI_SAMPLE;
  } else {
    return false;
  }
  const GFont font = ui_fonts()->section;
  GSize size = graphics_text_layout_get_content_size(text, font, GRect(0, 0, 100, 20),
                                                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);
  int16_t w = size.w + 10;
  GRect pill = GRect(area.origin.x + area.size.w - w, area.origin.y + (area.size.h - 16) / 2, w, 16);
  graphics_context_set_fill_color(ctx, fill);
  graphics_fill_rect(ctx, pill, 4, GCornersAll);
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, text, font, GRect(pill.origin.x, pill.origin.y - 2, pill.size.w, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  return true;
}

void ui_draw_header(GContext *ctx, GRect bar, const char *title) {
  graphics_context_set_fill_color(ctx, UI_BG);
  graphics_fill_rect(ctx, bar, 0, GCornerNone);
  const UiFonts *f = ui_fonts();
  graphics_context_set_text_color(ctx, UI_ACCENT);
  graphics_draw_text(ctx, title, f->section, GRect(bar.origin.x + 8, bar.origin.y + 3, 100, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  GRect right = GRect(bar.origin.x + 8, bar.origin.y, bar.size.w - 16, bar.size.h);
  if (!ui_draw_state_badge(ctx, right)) {
    char clock[8];
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(clock, sizeof(clock), clock_is_24h_style() ? "%H:%M" : "%I:%M", t);
    const char *shown = (!clock_is_24h_style() && clock[0] == '0') ? clock + 1 : clock;
    graphics_context_set_text_color(ctx, UI_DIM);
    graphics_draw_text(ctx, shown, f->section, GRect(right.origin.x, bar.origin.y + 3, right.size.w, 18),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentRight, NULL);
  }
}
