// Hue Lights: values shared with src/pkjs/lights.js. Keep both in sync.
#pragma once

#define MAX_ROWS 48
#define NAME_BYTES 24     // includes NUL; PKJS caps names at 23 bytes
#define TOAST_BYTES 40    // includes NUL

enum { CMD_ROW = 1, CMD_STATUS = 2, CMD_BEAT = 3, CMD_TOAST = 4 };
enum { OP_POWER = 1, OP_BRIGHTNESS = 2 };
enum { KIND_HOME = 0, KIND_ROOM = 1, KIND_LIGHT = 2, KIND_COUNT = 3 };
enum { FLAG_ON = 1, FLAG_REACHABLE = 2, FLAG_HAS_BRI = 4, FLAG_ALL = 7 };
enum {
  STATUS_OK = 0,
  STATUS_LOADING = 1,
  STATUS_NO_PLUGIN = 2,
  STATUS_NOT_PAIRED = 3,
  STATUS_NO_PERMISSION = 4,
  STATUS_UNREACHABLE = 5,
  STATUS_EMPTY = 6,
  STATUS_NO_API = 7,
  STATUS_ERROR = 8,
  STATUS_MAX = 8
};
