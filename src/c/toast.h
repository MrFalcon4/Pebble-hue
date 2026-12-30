// Hue Lights: a short message bar at the bottom of whichever window is on top.
#pragma once
#include <pebble.h>

void toast_init(void);
void toast_deinit(void);
void toast_show(const char *text, bool error);
// Call from a window's unload so the bar never outlives the layer tree it sits in.
void toast_detach_from(Window *window);
