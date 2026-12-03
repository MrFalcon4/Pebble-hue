#pragma once
#include <pebble.h>

void list_window_push(void);
void list_window_destroy(void);
void list_window_refresh(int change);  // CHANGE_* mask from model.h
void list_window_tick(void);      // minute tick (clock / STALE age)
void list_window_relayout(void);  // unobstructed area changed
