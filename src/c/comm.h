// Hue Lights: AppMessage with the phone. Every inbound tuple is type- and
// length-checked before use. Actions are queued (latest per target and op),
// retried a bounded number of times, and rolled back with a visible message
// if the phone never takes them or never answers.
#pragma once
#include <pebble.h>

typedef void (*CommChangedHandler)(int change_mask);   // CHANGE_* from model.h
typedef void (*CommToastHandler)(const char *text, bool error);

void comm_init(CommChangedHandler changed, CommToastHandler toast);
void comm_deinit(void);
// Applies the change optimistically and sends it.
void comm_send_action(int32_t key, int op, int value);
