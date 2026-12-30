#include "comm.h"
#include "model.h"
#include "perf.h"
#include "text_util.h"

#define INBOX_SIZE 256
#define OUTBOX_SIZE 64
#define ACTION_SLOTS 4
#define ACTION_MAX_ATTEMPTS 3
#define RETRY_BASE_MS 300
#define CONFIRM_TIMEOUT_MS 20000   // phone took it but never echoed the row
#define HELLO_MAX_TRIES 6

typedef struct {
  int32_t key;      // 0 = empty
  uint8_t op;
  uint8_t value;
  uint8_t attempts;
} PendingAction;

typedef struct {
  int32_t key;      // 0 = empty
  uint32_t sent_ms; // watch uptime-ish ms when the phone acked it
} Awaiting;

static CommChangedHandler s_changed;
static CommToastHandler s_toast;
static PendingAction s_queue[ACTION_SLOTS];
static Awaiting s_awaiting[ACTION_SLOTS];
static PendingAction s_in_flight;     // key 0 while a hello (or nothing) is in flight
static bool s_sending;
static bool s_hello_wanted;
static int s_hello_tries;
static AppTimer *s_hello_timer;
static AppTimer *s_retry_timer;
static AppTimer *s_confirm_timer;

static void notify(int change) {
  if (change > 0 && s_changed) s_changed(change);
}

static void notify_inbound(int change) {
  if (change > 0) notify(change);
  else g_perf.skipped++;
}

static uint32_t now_ms(void) {
  time_t s;
  uint16_t ms;
  time_ms(&s, &ms);
  return (uint32_t)s * 1000u + ms;
}

// ---------------------------------------------------------------- tuple readers

static bool read_int(DictionaryIterator *iter, uint32_t key, int32_t *out) {
  Tuple *t = dict_find(iter, key);
  if (!t) return false;
  if (t->type == TUPLE_INT) {
    if (t->length == 1) { *out = t->value->int8; return true; }
    if (t->length == 2) { *out = t->value->int16; return true; }
    if (t->length == 4) { *out = t->value->int32; return true; }
  } else if (t->type == TUPLE_UINT) {
    if (t->length == 1) { *out = t->value->uint8; return true; }
    if (t->length == 2) { *out = t->value->uint16; return true; }
    if (t->length == 4 && t->value->uint32 <= 0x7fffffff) { *out = (int32_t)t->value->uint32; return true; }
  }
  return false;
}

// Copies a cstring tuple through text_copy_clean; false if missing, mistyped or empty.
static bool read_text(DictionaryIterator *iter, uint32_t key, char *dst, size_t size) {
  Tuple *t = dict_find(iter, key);
  if (!t || t->type != TUPLE_CSTRING || t->length == 0 || size == 0) return false;
  return text_copy_clean(dst, size, t->value->cstring, t->length) > 0;
}

// ---------------------------------------------------------------- confirmation

static void confirm_timer_fired(void *data);
static void pump(void);

static void arm_confirm_timer(void) {
  if (s_confirm_timer) return;
  for (int i = 0; i < ACTION_SLOTS; i++) {
    if (s_awaiting[i].key) {
      s_confirm_timer = app_timer_register(1000, confirm_timer_fired, NULL);
      return;
    }
  }
}

static void confirm_timer_fired(void *data) {
  s_confirm_timer = NULL;
  uint32_t t = now_ms();
  int change = 0;
  for (int i = 0; i < ACTION_SLOTS; i++) {
    if (s_awaiting[i].key && t - s_awaiting[i].sent_ms >= CONFIRM_TIMEOUT_MS) {
      APP_LOG(APP_LOG_LEVEL_WARNING, "action: no answer from phone, rolling back");
      change |= model_rollback(s_awaiting[i].key);
      s_awaiting[i].key = 0;
      if (s_toast) s_toast("No answer from phone", true);
    }
  }
  notify(change);
  arm_confirm_timer();
}

static void await_confirmation(int32_t key) {
  int slot = 0;
  for (int i = 0; i < ACTION_SLOTS; i++) {
    if (s_awaiting[i].key == key || s_awaiting[i].key == 0) { slot = i; break; }
    if (s_awaiting[i].sent_ms < s_awaiting[slot].sent_ms) slot = i;  // else reuse the oldest
  }
  s_awaiting[slot] = (Awaiting){ .key = key, .sent_ms = now_ms() };
  arm_confirm_timer();
}

static void confirmed(int32_t key) {
  for (int i = 0; i < ACTION_SLOTS; i++) {
    if (s_awaiting[i].key == key) s_awaiting[i].key = 0;
  }
}

// ---------------------------------------------------------------- inbound

static int handle_row(DictionaryIterator *iter) {
  int32_t idx, total, key, kind, flags, bri;
  if (!read_int(iter, MESSAGE_KEY_idx, &idx) || !read_int(iter, MESSAGE_KEY_total, &total) ||
      !read_int(iter, MESSAGE_KEY_key, &key) || !read_int(iter, MESSAGE_KEY_kind, &kind) ||
      !read_int(iter, MESSAGE_KEY_flags, &flags) || !read_int(iter, MESSAGE_KEY_bri, &bri)) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "row: missing or mistyped field");
    return 0;
  }
  if (idx < 0 || idx >= MAX_ROWS || total < 1 || total > MAX_ROWS || idx >= total || key <= 0 ||
      kind < 0 || kind >= KIND_COUNT || flags < 0 || (flags & ~FLAG_ALL) || bri < 0 || bri > 100) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "row: out of range");
    return 0;
  }
  Row row;
  memset(&row, 0, sizeof(row));
  if (!read_text(iter, MESSAGE_KEY_name, row.name, sizeof(row.name))) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "row: no name");
    return 0;
  }
  row.key = key;
  row.kind = (uint8_t)kind;
  row.flags = (uint8_t)flags;
  row.bri = (uint8_t)bri;
  int change = model_set_row((int)idx, (int)total, &row);
  if (change < 0) return 0;
  confirmed(key);
  // Something still queued here keeps showing the requested state until it goes out.
  for (int i = 0; i < ACTION_SLOTS; i++) {
    if (s_queue[i].key == key) change |= model_apply_optimistic(key, s_queue[i].op, s_queue[i].value);
  }
  if (s_in_flight.key == key) change |= model_apply_optimistic(key, s_in_flight.op, s_in_flight.value);
  return change;
}

static void inbox_received(DictionaryIterator *iter, void *context) {
  int32_t cmd = 0, v;
  if (!read_int(iter, MESSAGE_KEY_cmd, &cmd)) return;
  int change = 0;
  switch (cmd) {
    case CMD_ROW:
      change = handle_row(iter);
      break;
    case CMD_STATUS:
      if (read_int(iter, MESSAGE_KEY_status, &v) && v >= 0 && v <= STATUS_MAX) change |= model_set_status((uint8_t)v);
      if (read_int(iter, MESSAGE_KEY_sample, &v)) change |= model_set_sample(v == 1);
      break;
    case CMD_BEAT:
      if (read_int(iter, MESSAGE_KEY_age, &v)) change |= model_mark_fresh(v);
      if (read_int(iter, MESSAGE_KEY_sample, &v)) change |= model_set_sample(v == 1);
      break;
    case CMD_TOAST: {
      char text[TOAST_BYTES];
      if (read_text(iter, MESSAGE_KEY_text, text, sizeof(text)) && s_toast) s_toast(text, true);
      break;
    }
    default:
      break;
  }
  notify_inbound(change);
}

static void inbox_dropped(AppMessageResult reason, void *context) {
  // Our buffer overflowed or the app was busy: ask for a full resend.
  APP_LOG(APP_LOG_LEVEL_WARNING, "inbox dropped: %d", (int)reason);
  s_hello_wanted = true;
  pump();
}

// ---------------------------------------------------------------- outbound


static void retry_timer_fired(void *data) {
  s_retry_timer = NULL;
  pump();
}

static void retry_in(uint32_t ms) {
  if (s_retry_timer) app_timer_reschedule(s_retry_timer, ms);
  else s_retry_timer = app_timer_register(ms, retry_timer_fired, NULL);
}

static void hello_timer_fired(void *data) {
  s_hello_timer = NULL;
  s_hello_wanted = true;
  pump();
}

static void hello_retry_later(void) {
  if (s_hello_timer || s_hello_tries >= HELLO_MAX_TRIES) return;
  s_hello_timer = app_timer_register(1000u << s_hello_tries, hello_timer_fired, NULL);
  s_hello_tries++;
}

static void give_up(PendingAction a, const char *why) {
  APP_LOG(APP_LOG_LEVEL_WARNING, "action: giving up (%s)", why);
  int change = model_rollback(a.key);
  if (s_toast) s_toast(why, true);
  notify(change);
}

// Put an action back at the front of the queue for another try, or give up.
static void requeue_or_give_up(PendingAction a) {
  a.attempts++;
  if (a.attempts >= ACTION_MAX_ATTEMPTS || !connection_service_peek_pebble_app_connection()) {
    give_up(a, connection_service_peek_pebble_app_connection() ? "Couldn't reach phone" : "Phone not connected");
    return;
  }
  // A newer change for the same target already waiting wins.
  for (int i = 0; i < ACTION_SLOTS; i++) {
    if (s_queue[i].key == a.key && s_queue[i].op == a.op) return;
  }
  if (s_queue[ACTION_SLOTS - 1].key != 0) {
    give_up(s_queue[ACTION_SLOTS - 1], "Too many changes");
  }
  for (int j = ACTION_SLOTS - 1; j > 0; j--) s_queue[j] = s_queue[j - 1];
  s_queue[0] = a;
  retry_in(RETRY_BASE_MS * a.attempts);
}

static bool take_action(PendingAction *out) {
  if (s_queue[0].key == 0) return false;
  *out = s_queue[0];
  for (int j = 0; j < ACTION_SLOTS - 1; j++) s_queue[j] = s_queue[j + 1];
  s_queue[ACTION_SLOTS - 1].key = 0;
  return true;
}

static void pump(void) {
  if (s_sending || s_retry_timer) return;
  DictionaryIterator *out;
  if (s_hello_wanted) {
    if (app_message_outbox_begin(&out) != APP_MSG_OK) { hello_retry_later(); return; }
    dict_write_uint8(out, MESSAGE_KEY_hello, 1);
    if (app_message_outbox_send() != APP_MSG_OK) { hello_retry_later(); return; }
    s_hello_wanted = false;
    s_in_flight.key = 0;
    s_sending = true;
    return;
  }
  PendingAction a;
  if (!take_action(&a)) return;
  AppMessageResult r = app_message_outbox_begin(&out);
  if (r != APP_MSG_OK) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "outbox begin: %d", (int)r);
    requeue_or_give_up(a);
    return;
  }
  dict_write_int32(out, MESSAGE_KEY_key, a.key);
  dict_write_uint8(out, MESSAGE_KEY_op, a.op);
  dict_write_uint8(out, MESSAGE_KEY_value, a.value);
  r = app_message_outbox_send();
  if (r != APP_MSG_OK) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "outbox send: %d", (int)r);
    requeue_or_give_up(a);
    return;
  }
  s_in_flight = a;
  s_sending = true;
}

static void outbox_sent(DictionaryIterator *iter, void *context) {
  s_sending = false;
  if (s_in_flight.key != 0) await_confirmation(s_in_flight.key);
  s_in_flight.key = 0;
  s_hello_tries = 0;
  pump();
}

static void outbox_failed(DictionaryIterator *iter, AppMessageResult reason, void *context) {
  s_sending = false;
  APP_LOG(APP_LOG_LEVEL_WARNING, "outbox failed: %d", (int)reason);
  if (s_in_flight.key != 0) {
    PendingAction a = s_in_flight;
    s_in_flight.key = 0;
    requeue_or_give_up(a);   // set_on / set_brightness carry absolute values: safe to resend
  } else {
    hello_retry_later();
  }
  pump();
}

void comm_send_action(int32_t key, int op, int value) {
  if (key == 0 || (op != OP_POWER && op != OP_BRIGHTNESS) || value < 0 || value > 100) return;
  if (op == OP_POWER && value > 1) return;
  if (!connection_service_peek_pebble_app_connection()) {
    if (s_toast) s_toast("Phone not connected", true);
    return;
  }
  int change = model_apply_optimistic(key, op, value);
  int slot = -1;
  for (int i = 0; i < ACTION_SLOTS; i++) {
    if (s_queue[i].key == key && s_queue[i].op == op) { slot = i; break; }  // latest wins
  }
  if (slot < 0) {
    for (int i = 0; i < ACTION_SLOTS; i++) {
      if (s_queue[i].key == 0) { slot = i; break; }
    }
  }
  if (slot < 0) {
    // Full: the oldest queued change gives way, visibly.
    PendingAction oldest;
    take_action(&oldest);
    give_up(oldest, "Too many changes");
    slot = ACTION_SLOTS - 1;
  }
  s_queue[slot] = (PendingAction){ .key = key, .op = (uint8_t)op, .value = (uint8_t)value, .attempts = 0 };
  notify(change);
  pump();
}

static void connection_changed(bool connected) {
  APP_LOG(APP_LOG_LEVEL_INFO, "phone %s", connected ? "connected" : "disconnected");
  int change = model_set_connected(connected);
  if (connected) {
    // Resync: the phone may have restarted PKJS or missed updates.
    s_hello_tries = 0;
    s_hello_wanted = true;
    pump();
  } else {
    PendingAction a;
    while (take_action(&a)) change |= model_rollback(a.key);
  }
  notify(change);
}

void comm_init(CommChangedHandler changed, CommToastHandler toast) {
  memset(s_queue, 0, sizeof(s_queue));
  memset(s_awaiting, 0, sizeof(s_awaiting));
  memset(&s_in_flight, 0, sizeof(s_in_flight));
  s_sending = false;
  s_hello_tries = 0;
  s_hello_timer = s_retry_timer = s_confirm_timer = NULL;
  s_changed = changed;
  s_toast = toast;
  app_message_register_inbox_received(inbox_received);
  app_message_register_inbox_dropped(inbox_dropped);
  app_message_register_outbox_sent(outbox_sent);
  app_message_register_outbox_failed(outbox_failed);
  app_message_open(INBOX_SIZE, OUTBOX_SIZE);
  connection_service_subscribe((ConnectionHandlers){ .pebble_app_connection_handler = connection_changed });
  model_set_connected(connection_service_peek_pebble_app_connection());
  s_hello_wanted = true;
  pump();
}

void comm_deinit(void) {
  connection_service_unsubscribe();
  if (s_hello_timer) { app_timer_cancel(s_hello_timer); s_hello_timer = NULL; }
  if (s_retry_timer) { app_timer_cancel(s_retry_timer); s_retry_timer = NULL; }
  if (s_confirm_timer) { app_timer_cancel(s_confirm_timer); s_confirm_timer = NULL; }
  app_message_deregister_callbacks();
}
