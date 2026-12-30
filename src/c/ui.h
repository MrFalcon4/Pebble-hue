// Hue Lights: shared look. Black background, DarkGray selection, ChromeYellow
// for lights that are on; badges drawn with primitives (no bitmaps).
#pragma once
#include <pebble.h>
#include "model.h"

#define UI_BG GColorBlack
#define UI_HILITE GColorDarkGray
#define UI_DIM GColorLightGray
#define UI_ACCENT GColorChromeYellow
#define UI_ERROR GColorRed
#define UI_STALE GColorOrange
#define UI_SAMPLE GColorVividCerulean
#define UI_HEADER_H 24

typedef struct {
  GFont name;       // Gothic 18 Bold
  GFont status;     // Gothic 14
  GFont section;    // Gothic 14 Bold
  GFont title;      // Gothic 24 Bold
  GFont body;       // Gothic 18
  GFont big;        // Bitham 42 Bold
} UiFonts;

const UiFonts *ui_fonts(void);

// Short state text for a row: "On · 70%", "On", "Off", "Unreachable".
void ui_row_status(const Row *row, char *buf, size_t size);
const char *ui_kind_label(uint8_t kind);
// Accent for the status text: ChromeYellow when on, LightGray off, DarkGray unreachable.
GColor ui_status_color(const Row *row, bool highlighted);
// Round badge with a glyph for the kind, filled with the accent when on.
void ui_draw_badge(GContext *ctx, GPoint center, int radius, const Row *row, bool highlighted);
// Top strip: title on the left, then STALE / SAMPLE badge or the time on the right.
void ui_draw_header(GContext *ctx, GRect bar, const char *title);
// Small pill badge (STALE 4m / SAMPLE) at the right end of `area`; returns false if none.
bool ui_draw_state_badge(GContext *ctx, GRect area);
