#pragma once
#include <pebble.h>

void detail_window_push(int32_t key);
void detail_window_destroy(void);
void detail_window_refresh(int change);
void detail_window_tick(void);
void detail_window_relayout(void);
