#include "level_logic.h"

static int clamp_snap(int v) {
  if (v < LEVEL_MIN) v = LEVEL_MIN;
  if (v > LEVEL_MAX) v = LEVEL_MAX;
  // Round to the nearest step (both are non-negative here).
  v = ((v - LEVEL_MIN + LEVEL_STEP / 2) / LEVEL_STEP) * LEVEL_STEP + LEVEL_MIN;
  if (v > LEVEL_MAX) v = LEVEL_MAX;
  return v;
}

static bool set_value(Level *level, int v) {
  v = clamp_snap(v);
  if (v == level->value) return false;
  level->value = v;
  level->pending = true;
  return true;
}

void level_init(Level *level, int current) {
  level->value = clamp_snap(current);
  level->drag_base = level->value;
  level->pending = false;
}

bool level_step(Level *level, int direction) {
  if (direction == 0) return false;
  return set_value(level, level->value + (direction > 0 ? LEVEL_STEP : -LEVEL_STEP));
}

void level_drag_begin(Level *level) {
  level->drag_base = level->value;
}

bool level_drag_update(Level *level, int delta_y_px) {
  // Whole steps only; truncation toward zero keeps a small wobble from moving it.
  int steps = -delta_y_px / LEVEL_DRAG_PX_PER_STEP;
  if (steps > (LEVEL_MAX - LEVEL_MIN) / LEVEL_STEP) steps = (LEVEL_MAX - LEVEL_MIN) / LEVEL_STEP;
  if (steps < -(LEVEL_MAX - LEVEL_MIN) / LEVEL_STEP) steps = -(LEVEL_MAX - LEVEL_MIN) / LEVEL_STEP;
  return set_value(level, level->drag_base + steps * LEVEL_STEP);
}

bool level_take_pending(Level *level) {
  if (!level->pending) return false;
  level->pending = false;
  return true;
}
