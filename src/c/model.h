// Hue Lights: the rows the phone sent (home, rooms, lights), the phone's
// status, freshness, and the persisted snapshot.
#pragma once
#include <pebble.h>
#include "protocol.h"

typedef struct {
  int32_t key;            // stable id from the phone (hash of kind + instanceId); never 0
  uint8_t kind;           // KIND_*
  uint8_t flags;          // FLAG_*
  uint8_t bri;            // 0..100
  uint8_t valid;          // 1 once received (or loaded)
  char name[NAME_BYTES];  // NUL-terminated UTF-8
} Row;

// What a change touched, so the UI redraws only when something visible changed.
enum {
  CHANGE_STRUCTURE = 1,  // rows added/removed/regrouped: menus must reload
  CHANGE_ROWS = 2,       // a row's content changed: repaint
  CHANGE_STATUS = 4,     // setup / status screen may change
  CHANGE_HEADER = 8,     // STALE / SAMPLE / phone badge
};

void model_init(void);
void model_deinit(void);

int model_total(void);                 // rows the phone said exist (0..MAX_ROWS)
const Row *model_row(int index);       // NULL if out of range or not received yet
int model_index_of_key(int32_t key);   // -1 if gone
bool model_has_rows(void);             // any valid row

// Stores a validated row from the phone.
int model_set_row(int index, int total, const Row *row);  // CHANGE_* mask, -1 if rejected
int model_set_status(uint8_t status);
uint8_t model_status(void);
int model_set_sample(bool sample);
bool model_is_sample(void);

// The phone's data is `age_sec` old as of now.
int model_mark_fresh(int32_t age_sec);
bool model_is_stale(time_t now);
int model_age_minutes(time_t now);

// Optimistic change before the phone confirms; rollback restores the phone's last values.
int model_apply_optimistic(int32_t key, int op, int value);
int model_rollback(int32_t key);

// Phone (Pebble app) connection, for the header badge.
int model_set_connected(bool connected);
bool model_is_connected(void);

// True if the list should be hidden behind a setup / status screen.
bool model_shows_setup(void);
