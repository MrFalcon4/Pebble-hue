// Minimal host stand-in for the Pebble SDK pieces model.c uses: an in-memory
// persist store with the real per-key size limit, and a settable clock.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define PERSIST_DATA_MAX_LENGTH 256
#define APP_LOG_LEVEL_INFO 0
#define APP_LOG_LEVEL_WARNING 1
#define APP_LOG(level, ...) do { (void)(level); if (0) printf(__VA_ARGS__); } while (0)

typedef struct { bool used; int size; uint8_t data[PERSIST_DATA_MAX_LENGTH]; } ShimSlot;
extern ShimSlot g_persist[512];
extern time_t g_now;

#define time(p) (g_now)

static inline bool persist_exists(uint32_t key) { return key < 512 && g_persist[key].used; }
static inline int persist_get_size(uint32_t key) { return persist_exists(key) ? g_persist[key].size : -1; }
static inline int persist_delete(uint32_t key) { if (key < 512) g_persist[key].used = false; return 0; }
static inline int persist_write_data(uint32_t key, const void *d, size_t n) {
  if (key >= 512 || n > PERSIST_DATA_MAX_LENGTH) return -1;
  g_persist[key].used = true; g_persist[key].size = (int)n; memcpy(g_persist[key].data, d, n); return (int)n;
}
static inline int persist_read_data(uint32_t key, void *d, size_t n) {
  if (!persist_exists(key)) return -1;
  size_t m = (size_t)g_persist[key].size < n ? (size_t)g_persist[key].size : n;
  memcpy(d, g_persist[key].data, m); return (int)m;
}
static inline int persist_write_int(uint32_t key, int32_t v) { return persist_write_data(key, &v, sizeof(v)); }
static inline int32_t persist_read_int(uint32_t key) {
  int32_t v = 0;
  if (persist_get_size(key) == (int)sizeof(v)) persist_read_data(key, &v, sizeof(v));
  return v;
}

#ifdef SHIM_COMM
// ---- AppMessage, timers, connection service and dictionaries for comm.c ----
#include <stdlib.h>
typedef enum { APP_MSG_OK = 0, APP_MSG_SEND_TIMEOUT = 2, APP_MSG_NOT_CONNECTED = 4, APP_MSG_BUSY = 64 } AppMessageResult;
typedef enum { TUPLE_BYTE_ARRAY = 0, TUPLE_CSTRING = 1, TUPLE_UINT = 2, TUPLE_INT = 3 } TupleType;
typedef union { char cstring[48]; int8_t int8; uint8_t uint8; int16_t int16; uint16_t uint16; int32_t int32; uint32_t uint32; } TupleValue;
typedef struct { uint32_t key; TupleType type; uint16_t length; TupleValue value[1]; } Tuple;
typedef struct { Tuple tuples[16]; int n; } DictionaryIterator;
enum { MESSAGE_KEY_hello = 1, MESSAGE_KEY_cmd, MESSAGE_KEY_idx, MESSAGE_KEY_total, MESSAGE_KEY_key, MESSAGE_KEY_kind,
       MESSAGE_KEY_name, MESSAGE_KEY_flags, MESSAGE_KEY_bri, MESSAGE_KEY_age, MESSAGE_KEY_sample, MESSAGE_KEY_status,
       MESSAGE_KEY_op, MESSAGE_KEY_value, MESSAGE_KEY_text };

static inline Tuple *dict_find(const DictionaryIterator *d, uint32_t key) {
  for (int i = 0; i < d->n; i++) if (d->tuples[i].key == key) return (Tuple *)&d->tuples[i];
  return NULL;
}
static inline int dict_add_int(DictionaryIterator *d, uint32_t key, TupleType t, int len, int32_t v) {
  Tuple *x = &d->tuples[d->n++];
  memset(x, 0, sizeof(*x)); x->key = key; x->type = t; x->length = (uint16_t)len;
  if (len == 1) x->value->int8 = (int8_t)v; else x->value->int32 = v;
  return 0;
}
static inline int dict_write_uint8(DictionaryIterator *d, uint32_t k, uint8_t v) { return dict_add_int(d, k, TUPLE_UINT, 1, v); }
static inline int dict_write_int32(DictionaryIterator *d, uint32_t k, int32_t v) { return dict_add_int(d, k, TUPLE_INT, 4, v); }

typedef void (*AppMessageInboxReceived)(DictionaryIterator *, void *);
typedef void (*AppMessageInboxDropped)(AppMessageResult, void *);
typedef void (*AppMessageOutboxSent)(DictionaryIterator *, void *);
typedef void (*AppMessageOutboxFailed)(DictionaryIterator *, AppMessageResult, void *);
extern AppMessageInboxReceived g_inbox_received; extern AppMessageInboxDropped g_inbox_dropped;
extern AppMessageOutboxSent g_outbox_sent; extern AppMessageOutboxFailed g_outbox_failed;
extern AppMessageResult g_begin_result, g_send_result;
extern DictionaryIterator g_outbox, g_sent_log[64]; extern int g_sent_count, g_begin_calls;
extern uint32_t g_ms;   // virtual clock, ms
static inline void app_message_register_inbox_received(AppMessageInboxReceived f) { g_inbox_received = f; }
static inline void app_message_register_inbox_dropped(AppMessageInboxDropped f) { g_inbox_dropped = f; }
static inline void app_message_register_outbox_sent(AppMessageOutboxSent f) { g_outbox_sent = f; }
static inline void app_message_register_outbox_failed(AppMessageOutboxFailed f) { g_outbox_failed = f; }
static inline void app_message_deregister_callbacks(void) {}
static inline AppMessageResult app_message_open(uint32_t a, uint32_t b) { (void)a; (void)b; return APP_MSG_OK; }
static inline AppMessageResult app_message_outbox_begin(DictionaryIterator **it) {
  g_begin_calls++;
  if (g_begin_result != APP_MSG_OK) return g_begin_result;
  g_outbox.n = 0; *it = &g_outbox; return APP_MSG_OK;
}
static inline AppMessageResult app_message_outbox_send(void) {
  if (g_send_result != APP_MSG_OK) return g_send_result;
  g_sent_log[g_sent_count++ % 64] = g_outbox; return APP_MSG_OK;
}

typedef void (*AppTimerCallback)(void *);
typedef struct AppTimer { bool active; uint32_t due; AppTimerCallback cb; void *data; } AppTimer;
extern AppTimer g_timers[16];
static inline AppTimer *app_timer_register(uint32_t ms, AppTimerCallback cb, void *data) {
  for (int i = 0; i < 16; i++) if (!g_timers[i].active) { g_timers[i] = (AppTimer){ true, g_ms + ms, cb, data }; return &g_timers[i]; }
  abort();
}
static inline bool app_timer_reschedule(AppTimer *t, uint32_t ms) { if (!t->active) return false; t->due = g_ms + ms; return true; }
static inline void app_timer_cancel(AppTimer *t) { t->active = false; }
static inline void time_ms(time_t *s, uint16_t *ms) { *s = (time_t)(g_ms / 1000); *ms = (uint16_t)(g_ms % 1000); }

typedef void (*ConnectionHandler)(bool);
typedef struct { ConnectionHandler pebble_app_connection_handler; ConnectionHandler pebblekit_connection_handler; } ConnectionHandlers;
extern ConnectionHandler g_conn_handler; extern bool g_connected;
static inline void connection_service_subscribe(ConnectionHandlers h) { g_conn_handler = h.pebble_app_connection_handler; }
static inline void connection_service_unsubscribe(void) { g_conn_handler = NULL; }
static inline bool connection_service_peek_pebble_app_connection(void) { return g_connected; }
#endif
