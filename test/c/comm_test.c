// Host tests for comm.c with a fake AppMessage, virtual timers and a fake
// connection service: bounded send retry with backoff, give-up + rollback,
// the 20 s watch-side confirm timeout, latest-wins, queue overflow,
// disconnect/reconnect, and rejection of malformed rows.
#include <assert.h>
#include "../../src/c/comm.h"
#include "../../src/c/model.h"
#include "../../src/c/protocol.h"

ShimSlot g_persist[512];
time_t g_now = 1700000000;
AppMessageInboxReceived g_inbox_received; AppMessageInboxDropped g_inbox_dropped;
AppMessageOutboxSent g_outbox_sent; AppMessageOutboxFailed g_outbox_failed;
AppMessageResult g_begin_result, g_send_result;
DictionaryIterator g_outbox, g_sent_log[64]; int g_sent_count, g_begin_calls;
uint32_t g_ms = 100000;
AppTimer g_timers[16];
ConnectionHandler g_conn_handler; bool g_connected = true;

static char g_toast[64]; static int g_toasts; static int g_changes;
static void on_changed(int m) { (void)m; g_changes++; }
static void on_toast(const char *t, bool err) { (void)err; snprintf(g_toast, sizeof(g_toast), "%s", t); g_toasts++; }

static void advance(uint32_t ms) {
  uint32_t end = g_ms + ms;
  for (;;) {
    AppTimer *n = NULL;
    for (int i = 0; i < 16; i++) if (g_timers[i].active && g_timers[i].due <= end && (!n || g_timers[i].due < n->due)) n = &g_timers[i];
    if (!n) break;
    if (n->due > g_ms) g_ms = n->due;
    n->active = false; n->cb(n->data);
  }
  g_ms = end;
}

static int32_t sent_int(int i, uint32_t key) { Tuple *t = dict_find(&g_sent_log[i], key); assert(t); return t->length == 1 ? t->value->uint8 : t->value->int32; }

static void inbound_row(int idx, int total, int32_t key, int kind, int flags, int bri, const char *name) {
  DictionaryIterator d; d.n = 0;
  dict_add_int(&d, MESSAGE_KEY_cmd, TUPLE_UINT, 1, CMD_ROW);
  dict_add_int(&d, MESSAGE_KEY_idx, TUPLE_UINT, 1, idx);
  dict_add_int(&d, MESSAGE_KEY_total, TUPLE_UINT, 1, total);
  dict_add_int(&d, MESSAGE_KEY_key, TUPLE_INT, 4, key);
  dict_add_int(&d, MESSAGE_KEY_kind, TUPLE_UINT, 1, kind);
  dict_add_int(&d, MESSAGE_KEY_flags, TUPLE_UINT, 1, flags);
  dict_add_int(&d, MESSAGE_KEY_bri, TUPLE_UINT, 1, bri);
  Tuple *t = &d.tuples[d.n++]; memset(t, 0, sizeof(*t));
  t->key = MESSAGE_KEY_name; t->type = TUPLE_CSTRING; t->length = (uint16_t)(strlen(name) + 1); strcpy(t->value->cstring, name);
  g_inbox_received(&d, NULL);
}

static void reset(void) {
  memset(g_persist, 0, sizeof(g_persist)); memset(g_timers, 0, sizeof(g_timers));
  g_begin_result = g_send_result = APP_MSG_OK; g_sent_count = g_begin_calls = 0; g_toasts = g_changes = 0; g_toast[0] = 0;
  g_connected = true; model_deinit();
  model_init();
  comm_init(on_changed, on_toast);
  assert(g_sent_count == 1 && dict_find(&g_sent_log[0], MESSAGE_KEY_hello));  // hello goes out first
  g_outbox_sent(NULL, NULL);
  for (int i = 0; i < 3; i++) inbound_row(i, 3, 100 + i, KIND_LIGHT, FLAG_ON | FLAG_REACHABLE | FLAG_HAS_BRI, 50, "Lamp");
  g_sent_count = 0; g_begin_calls = 0;
}
static void done(void) { comm_deinit(); }
static int on_of(int32_t key) { return model_row(model_index_of_key(key))->flags & FLAG_ON; }

int main(void) {
  // 1. Happy path: optimistic, one message, confirmed by the echoed row; nothing happens later.
  reset();
  comm_send_action(100, OP_POWER, 0);
  assert(!on_of(100) && g_sent_count == 1);
  assert(sent_int(0, MESSAGE_KEY_key) == 100 && sent_int(0, MESSAGE_KEY_op) == OP_POWER && sent_int(0, MESSAGE_KEY_value) == 0);
  g_outbox_sent(NULL, NULL);
  inbound_row(0, 3, 100, KIND_LIGHT, FLAG_REACHABLE | FLAG_HAS_BRI, 0, "Lamp");
  advance(60000);
  assert(g_toasts == 0 && !on_of(100));
  done();

  // 2. Phone acked but never echoes the row: 20 s later it rolls back with a toast.
  reset();
  comm_send_action(101, OP_POWER, 0);
  g_outbox_sent(NULL, NULL);
  advance(19000); assert(!on_of(101) && g_toasts == 0);
  advance(2500);
  assert(on_of(101) && g_toasts == 1 && strcmp(g_toast, "No answer from phone") == 0);
  done();

  // 3. Outbox busy: attempts at +0, +300, +900 ms, then rollback + toast.
  reset();
  g_begin_result = APP_MSG_BUSY;
  comm_send_action(100, OP_BRIGHTNESS, 20);
  assert(model_row(0)->bri == 20 && g_begin_calls == 1);
  advance(299); assert(g_begin_calls == 1);
  advance(2);   assert(g_begin_calls == 2);
  advance(598); assert(g_begin_calls == 2);
  advance(2);   assert(g_begin_calls == 3);
  assert(model_row(0)->bri == 50 && g_toasts == 1 && strcmp(g_toast, "Couldn't reach phone") == 0);
  advance(10000); assert(g_begin_calls == 3 && g_sent_count == 0);  // gave up for good
  g_begin_result = APP_MSG_OK;
  comm_send_action(100, OP_BRIGHTNESS, 30);   // and the next try works
  assert(g_sent_count == 1);
  done();

  // 4. Send fails once (timeout), retried after 300 ms with the same absolute value, then acked.
  reset();
  comm_send_action(102, OP_BRIGHTNESS, 70);
  assert(g_sent_count == 1);
  g_outbox_failed(NULL, APP_MSG_SEND_TIMEOUT, NULL);
  assert(g_sent_count == 1);
  advance(301);
  assert(g_sent_count == 2 && sent_int(1, MESSAGE_KEY_value) == 70 && sent_int(1, MESSAGE_KEY_key) == 102);
  g_outbox_sent(NULL, NULL);
  assert(g_toasts == 0 && model_row(2)->bri == 70);
  done();

  // 5. Three failures in a row: gives up and rolls back.
  reset();
  comm_send_action(102, OP_BRIGHTNESS, 70);
  g_outbox_failed(NULL, APP_MSG_SEND_TIMEOUT, NULL); advance(301);
  g_outbox_failed(NULL, APP_MSG_SEND_TIMEOUT, NULL); advance(601);
  g_outbox_failed(NULL, APP_MSG_SEND_TIMEOUT, NULL);
  assert(g_sent_count == 3 && model_row(2)->bri == 50 && g_toasts == 1);
  advance(5000); assert(g_sent_count == 3);
  done();

  // 6. Latest wins: while one is in flight, ten changes for the same light leave only the newest queued.
  reset();
  comm_send_action(100, OP_BRIGHTNESS, 10);
  for (int v = 20; v <= 100; v += 10) comm_send_action(100, OP_BRIGHTNESS, v);
  assert(g_sent_count == 1);
  g_outbox_sent(NULL, NULL);
  assert(g_sent_count == 2 && sent_int(1, MESSAGE_KEY_value) == 100);
  g_outbox_sent(NULL, NULL);
  assert(g_sent_count == 2);
  done();

  // 7. Queue overflow: the oldest queued change is rolled back, visibly.
  reset();
  comm_send_action(100, OP_POWER, 0);         // in flight
  comm_send_action(101, OP_POWER, 0);         // queued 1..4 (4 slots)
  comm_send_action(102, OP_POWER, 0);
  comm_send_action(100, OP_BRIGHTNESS, 10);
  comm_send_action(101, OP_BRIGHTNESS, 10);
  assert(g_toasts == 0);
  comm_send_action(102, OP_BRIGHTNESS, 10);   // fifth waiting: pushes the oldest out
  assert(g_toasts == 1 && strcmp(g_toast, "Too many changes") == 0);
  assert(on_of(101));                         // oldest queued (101 power) undone
  done();

  // 8. Disconnect: queued changes undone, badge state set; reconnect sends hello.
  reset();
  comm_send_action(100, OP_POWER, 0);         // in flight
  comm_send_action(101, OP_POWER, 0);         // queued
  g_connected = false; g_conn_handler(false);
  assert(!model_is_connected() && on_of(101));
  g_connected = true; g_sent_count = 0; g_conn_handler(true);
  assert(model_is_connected());
  g_outbox_sent(NULL, NULL);                  // the in-flight action finishes first
  advance(10);
  assert(g_sent_count >= 1 && dict_find(&g_sent_log[g_sent_count - 1], MESSAGE_KEY_hello));
  done();

  // 9. Refused immediately while disconnected, no state change.
  reset();
  g_connected = false;
  comm_send_action(100, OP_POWER, 0);
  assert(on_of(100) && g_sent_count == 0 && strcmp(g_toast, "Phone not connected") == 0);
  done();

  // 10. Malformed inbound rows change nothing.
  reset();
  int before = g_changes;
  inbound_row(0, 3, 0, KIND_LIGHT, FLAG_ON, 50, "Zero key");
  inbound_row(0, 3, 100, 9, FLAG_ON, 50, "Bad kind");
  inbound_row(0, 3, 100, KIND_LIGHT, 0xF0, 50, "Bad flags");
  inbound_row(0, 3, 100, KIND_LIGHT, FLAG_ON, 101, "Bad bri");
  inbound_row(5, 3, 100, KIND_LIGHT, FLAG_ON, 50, "idx>=total");
  inbound_row(0, 99, 100, KIND_LIGHT, FLAG_ON, 50, "total too big");
  inbound_row(0, 3, 100, KIND_LIGHT, FLAG_ON, 50, "");
  assert(g_changes == before && strcmp(model_row(0)->name, "Lamp") == 0);
  inbound_row(0, 3, 100, KIND_LIGHT, FLAG_ON, 50, "Caf\xc3\xa9 \xff\x01 lamp that is far too long for the row");
  assert(strlen(model_row(0)->name) < NAME_BYTES);
  done();

  printf("comm: all tests passed (10 scenarios, virtual clock)\n");
  return 0;
}
