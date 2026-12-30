// Host tests for model.c: persisted snapshot round trip, corrupted persist
// data (never loaded, never crashes), change masks, optimistic + rollback.
#include <assert.h>
#include "../../src/c/model.c"

ShimSlot g_persist[512];
time_t g_now = 1700000000;

static void reset_statics(void) {
  memset(s_rows, 0, sizeof(s_rows));
  memset(s_conf_flags, 0, sizeof(s_conf_flags));
  memset(s_conf_bri, 0, sizeof(s_conf_bri));
  s_total = 0; s_status = STATUS_LOADING; s_sample = false; s_connected = true;
  s_fresh_at = 0; s_dirty = false; s_last_save = 0;
}

static void relaunch(void) {
  model_deinit();
  reset_statics();
  model_init();
}

static Row mk(int32_t key, uint8_t kind, uint8_t flags, uint8_t bri, const char *name) {
  Row r;
  memset(&r, 0, sizeof(r));
  r.key = key; r.kind = kind; r.flags = flags; r.bri = bri;
  snprintf(r.name, sizeof(r.name), "%s", name);
  return r;
}

static void fill(int total) {
  for (int i = 0; i < total; i++) {
    char name[24];
    snprintf(name, sizeof(name), "Light %d", i);
    Row r = mk(1000 + i, i == 0 ? KIND_HOME : KIND_LIGHT, FLAG_REACHABLE | FLAG_HAS_BRI | FLAG_ON, 50, name);
    assert(model_set_row(i, total, &r) >= 0);
  }
}

static uint32_t s_rng = 99;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5; return s_rng; }

int main(void) {
  // Round trip, at the maximum size.
  reset_statics(); model_init();
  fill(MAX_ROWS);
  model_mark_fresh(0);
  relaunch();
  assert(model_total() == MAX_ROWS);
  assert(strcmp(model_row(47)->name, "Light 47") == 0);
  assert(model_row(5)->bri == 50);

  // Change masks.
  Row same = *model_row(3);
  assert(model_set_row(3, MAX_ROWS, &same) == 0);
  Row dim = same; dim.bri = 20;
  assert(model_set_row(3, MAX_ROWS, &dim) == CHANGE_ROWS);
  Row other = mk(77, KIND_ROOM, 0, 0, "Den");
  assert(model_set_row(3, MAX_ROWS, &other) & CHANGE_STRUCTURE);
  assert(model_set_row(0, 10, &other) & CHANGE_STRUCTURE);       // total shrank
  assert(model_total() == 10);
  assert(model_set_row(10, 10, &other) == -1);                   // out of range
  assert(model_set_row(0, MAX_ROWS + 1, &other) == -1);
  Row bad = other; bad.bri = 101; assert(model_set_row(1, 10, &bad) == -1);
  bad = other; bad.flags = 0x80; assert(model_set_row(1, 10, &bad) == -1);
  bad = other; bad.kind = 9; assert(model_set_row(1, 10, &bad) == -1);
  bad = other; bad.key = 0; assert(model_set_row(1, 10, &bad) == -1);
  bad = other; memset(bad.name, 'A', sizeof(bad.name)); assert(model_set_row(1, 10, &bad) == -1);  // unterminated
  assert(model_set_status(STATUS_UNREACHABLE) & CHANGE_STATUS);
  assert(model_set_status(STATUS_UNREACHABLE) == 0);
  assert(model_set_connected(false) == CHANGE_HEADER && model_set_connected(false) == 0);
  model_set_connected(true);

  // Optimistic + rollback.
  fill(4);
  int32_t k = model_row(2)->key;
  assert(model_apply_optimistic(k, OP_POWER, 0) == CHANGE_ROWS);
  assert(!(model_row(2)->flags & FLAG_ON));
  assert(model_apply_optimistic(k, OP_POWER, 0) == 0);
  assert(model_rollback(k) == CHANGE_ROWS);
  assert(model_row(2)->flags & FLAG_ON);
  assert(model_rollback(k) == 0);
  assert(model_apply_optimistic(k, OP_BRIGHTNESS, 0) == CHANGE_ROWS && !(model_row(2)->flags & FLAG_ON));
  assert(model_rollback(k) == CHANGE_ROWS && model_row(2)->bri == 50);
  assert(model_apply_optimistic(424242, OP_POWER, 1) == 0);   // unknown key ignored

  // Staleness flips report a header change.
  g_now += 1000;
  assert(model_is_stale(g_now));
  assert(model_mark_fresh(0) == CHANGE_HEADER);
  assert(model_mark_fresh(0) == 0);
  g_now += 151;
  assert(model_is_stale(g_now));

  // Freshness survives a relaunch even when the rows were saved before the first beat.
  fill(4);
  s_dirty = false;               // as if the complete snapshot was just written
  g_now += 10;
  model_mark_fresh(0);
  relaunch();
  assert(!model_is_stale(g_now + 5));

  // Save a good 4-row snapshot to corrupt below.
  s_dirty = true;
  relaunch();
  assert(model_total() == 4);
  ShimSlot saved[512];
  memcpy(saved, g_persist, sizeof(saved));

  // Targeted corruption: each must load nothing.
  const struct { uint32_t key; int off; uint8_t val; int size; } cases[] = {
    {1, 0, 2, -1},                 // version 2
    {2, 0, 0, -1},                 // total 0
    {2, 0, 200, -1},               // total > MAX_ROWS
    {2, 0, 9, -1},                 // total says 9, chunk 1 missing
    {2, 0, 0, 3},                  // meta wrong size
    {100, 0, 0, 31},               // row chunk wrong size
    {100, 4, 7, -1},               // row 0 kind 7
    {100, 5, 0xF0, -1},            // row 0 bad flags
    {100, 32 + 6, 200, -1},        // row 1 bri 200
    {100, 32 + 7, 0, -1},          // row 1 not valid
  };
  for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
    memcpy(g_persist, saved, sizeof(saved));
    ShimSlot *slot = &g_persist[cases[c].key];
    if (cases[c].size >= 0) slot->size = cases[c].size;
    else slot->data[cases[c].off] = cases[c].val;
    reset_statics(); model_init();
    assert(model_total() == 0);
  }
  // Unterminated name in row 3.
  memcpy(g_persist, saved, sizeof(saved));
  memset(&g_persist[100].data[3 * 32 + 8], 'Z', 24);
  reset_statics(); model_init();
  assert(model_total() == 0);

  // Fuzz: random bytes over every persisted key; load must either take the
  // whole snapshot with every row passing row_ok, or nothing.
  int loaded = 0;
  for (int iter = 0; iter < 20000; iter++) {
    memcpy(g_persist, saved, sizeof(saved));
    int flips = 1 + (int)(rnd() % 6);
    for (int f = 0; f < flips; f++) {
      uint32_t key = (rnd() % 3 == 0) ? (1 + rnd() % 2) : (100 + rnd() % 7);
      ShimSlot *slot = &g_persist[key];
      switch (rnd() % 4) {
        case 0: slot->used = true; slot->size = (int)(rnd() % (PERSIST_DATA_MAX_LENGTH + 1)); break;
        case 1: slot->used = !slot->used; break;
        default: slot->data[rnd() % PERSIST_DATA_MAX_LENGTH] = (uint8_t)rnd(); break;
      }
    }
    reset_statics(); model_init();
    int t = model_total();
    assert(t >= 0 && t <= MAX_ROWS);
    for (int i = 0; i < t; i++) assert(model_row(i) && row_ok(model_row(i)));
    if (t) loaded++;
  }
  printf("model: all tests passed (20000 persist fuzz cases, %d still loaded a valid snapshot)\n", loaded);
  return 0;
}
