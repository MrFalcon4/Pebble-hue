// Brightness level state: stepping, clamping, drag mapping and the
// "something changed, not sent yet" flag behind the 700 ms debounce.
// Pure C (no pebble.h) so test/c/level_logic_test.c runs it on the host.
#pragma once
#include <stdbool.h>

#define LEVEL_MIN 0
#define LEVEL_MAX 100
#define LEVEL_STEP 10
#define LEVEL_DEBOUNCE_MS 700
#define LEVEL_DRAG_PX_PER_STEP 12

typedef struct {
  int value;        // always on the step grid, LEVEL_MIN..LEVEL_MAX
  int drag_base;    // value when the current drag started
  bool pending;     // changed since the last send
} Level;

// Starts at `current` (any int; clamped and snapped to the grid), nothing pending.
void level_init(Level *level, int current);
// One button step (+1 up / -1 down). Returns true if the value changed (and is now pending).
bool level_step(Level *level, int direction);
// Drag: call level_drag_begin at touch start, then level_drag_update with the
// vertical delta since the start (screen y grows downward, so dragging up raises).
void level_drag_begin(Level *level);
bool level_drag_update(Level *level, int delta_y_px);
// If a change is pending, clears it and returns true: the caller sends `value` now.
bool level_take_pending(Level *level);
