// Host tests for src/c/level_logic.c: stepping, clamping, snapping, drag and
// the debounce's pending flag (simulating the window's 700 ms timer).
#include <assert.h>
#include <stdio.h>
#include "level_logic.h"

static int sends;
static int last_sent = -1;

// The same rules as level_window.c: every change (re)arms a 700 ms timer; the
// timer, SELECT or BACK send if something is pending.
typedef struct { Level level; long deadline; long now; } Sim;

static void sim_changed(Sim *s) { s->deadline = s->now + LEVEL_DEBOUNCE_MS; }
static void sim_send(Sim *s) {
  s->deadline = -1;
  if (level_take_pending(&s->level)) { sends++; last_sent = s->level.value; }
}
static void sim_advance(Sim *s, long ms) {
  long end = s->now + ms;
  if (s->deadline >= 0 && s->deadline <= end) { s->now = s->deadline; sim_send(s); }
  s->now = end;
}
static void sim_press(Sim *s, int dir) { if (level_step(&s->level, dir)) sim_changed(s); }

int main(void) {
  Level l;
  level_init(&l, 74);
  assert(l.value == 70 && !l.pending);
  level_init(&l, 75);
  assert(l.value == 80);
  level_init(&l, -20);
  assert(l.value == 0);
  level_init(&l, 250);
  assert(l.value == 100);

  // Clamped at both ends; no change at the edge is not pending.
  assert(!level_step(&l, 1) && !l.pending);
  assert(level_step(&l, -1) && l.value == 90 && l.pending);
  assert(level_take_pending(&l) && !level_take_pending(&l));
  level_init(&l, 0);
  assert(!level_step(&l, -1));
  assert(!level_step(&l, 0));

  // Drag: up (negative y) raises, 12 px per step, truncates toward zero.
  level_init(&l, 50);
  level_drag_begin(&l);
  assert(!level_drag_update(&l, -11) && l.value == 50);
  assert(level_drag_update(&l, -12) && l.value == 60);
  assert(level_drag_update(&l, -50) && l.value == 90);
  assert(level_drag_update(&l, -1000) && l.value == 100);
  assert(level_drag_update(&l, 30) && l.value == 30);    // back down past the start
  assert(level_drag_update(&l, 5000) && l.value == 0);
  level_drag_begin(&l);
  assert(!level_drag_update(&l, 40) && l.value == 0);

  // Debounce: a run of presses is one send, 700 ms after the last press.
  Sim s = { .deadline = -1, .now = 0 };
  level_init(&s.level, 40);
  sim_press(&s, 1); sim_advance(&s, 300);
  sim_press(&s, 1); sim_advance(&s, 300);
  sim_press(&s, 1); sim_advance(&s, 699);
  assert(sends == 0);
  sim_advance(&s, 1);
  assert(sends == 1 && last_sent == 70);
  sim_advance(&s, 5000);
  assert(sends == 1);

  // SELECT/BACK before the timer: sent once at once, the timer then sends nothing.
  sim_press(&s, -1);
  sim_send(&s);
  assert(sends == 2 && last_sent == 60);
  sim_advance(&s, 1000);
  assert(sends == 2);

  // Closing with nothing changed sends nothing.
  sim_send(&s);
  assert(sends == 2);

  // Down to 0 = off is a normal value.
  level_init(&s.level, 10);
  sim_press(&s, -1); sim_advance(&s, 700);
  assert(sends == 3 && last_sent == 0);

  printf("level_logic: all tests passed\n");
  return 0;
}
