#include "model.h"

// Persist layout. Bump PERSIST_VERSION whenever Row or PersistMeta change shape.
#define PERSIST_KEY_VERSION 1
#define PERSIST_KEY_META 2
#define PERSIST_KEY_ROWS_BASE 100
#define PERSIST_VERSION 1
#define ROWS_PER_KEY 8
#define ROW_KEYS ((MAX_ROWS + ROWS_PER_KEY - 1) / ROWS_PER_KEY)
#define PERSIST_MIN_INTERVAL_S (5 * 60)
#define STALE_AFTER_S 150

typedef struct {
  uint8_t total;
  uint8_t sample;
  uint8_t reserved[2];
  int32_t fresh_at;  // watch clock, epoch seconds
} PersistMeta;

_Static_assert(sizeof(Row) == 32, "Row layout changed: bump PERSIST_VERSION");
_Static_assert(sizeof(Row) * ROWS_PER_KEY <= PERSIST_DATA_MAX_LENGTH, "row chunk too large for one persist key");
_Static_assert(sizeof(PersistMeta) <= PERSIST_DATA_MAX_LENGTH, "meta too large");
_Static_assert(MAX_ROWS <= 255, "total stored in a uint8_t");

static Row s_rows[MAX_ROWS];
static uint8_t s_conf_flags[MAX_ROWS];  // last values the phone sent, for rollback
static uint8_t s_conf_bri[MAX_ROWS];
static int s_total;
static uint8_t s_status = STATUS_LOADING;
static bool s_sample;
static bool s_connected = true;
static time_t s_fresh_at;
static bool s_dirty;
static time_t s_last_save;

static bool row_ok(const Row *r) {
  if (r->key == 0 || r->kind >= KIND_COUNT || (r->flags & ~FLAG_ALL) || r->bri > 100) return false;
  if (memchr(r->name, '\0', sizeof(r->name)) == NULL || r->name[0] == '\0') return false;
  return true;
}

static void save(void) {
  // Only a complete snapshot is worth keeping.
  if (s_total <= 0) return;
  for (int i = 0; i < s_total; i++) {
    if (!s_rows[i].valid) return;
  }
  PersistMeta meta = { .total = (uint8_t)s_total, .sample = s_sample ? 1 : 0, .fresh_at = (int32_t)s_fresh_at };
  persist_write_int(PERSIST_KEY_VERSION, PERSIST_VERSION);
  persist_write_data(PERSIST_KEY_META, &meta, sizeof(meta));
  for (int k = 0; k < ROW_KEYS; k++) {
    uint32_t key = PERSIST_KEY_ROWS_BASE + (uint32_t)k;
    int first = k * ROWS_PER_KEY;
    int n = s_total - first;
    if (n > ROWS_PER_KEY) n = ROWS_PER_KEY;
    if (n > 0) {
      persist_write_data(key, &s_rows[first], (size_t)n * sizeof(Row));
    } else if (persist_exists(key)) {
      persist_delete(key);
    }
  }
  s_dirty = false;
  s_last_save = time(NULL);
}

static void load(void) {
  if (!persist_exists(PERSIST_KEY_VERSION) || persist_read_int(PERSIST_KEY_VERSION) != PERSIST_VERSION) return;
  PersistMeta meta;
  if (persist_get_size(PERSIST_KEY_META) != (int)sizeof(meta) ||
      persist_read_data(PERSIST_KEY_META, &meta, sizeof(meta)) != (int)sizeof(meta)) return;
  if (meta.total == 0 || meta.total > MAX_ROWS) return;
  static Row tmp[MAX_ROWS];
  for (int k = 0; k * ROWS_PER_KEY < meta.total; k++) {
    uint32_t key = PERSIST_KEY_ROWS_BASE + (uint32_t)k;
    int first = k * ROWS_PER_KEY;
    int n = meta.total - first;
    if (n > ROWS_PER_KEY) n = ROWS_PER_KEY;
    int bytes = n * (int)sizeof(Row);
    if (persist_get_size(key) != bytes || persist_read_data(key, &tmp[first], (size_t)bytes) != bytes) return;
  }
  for (int i = 0; i < meta.total; i++) {
    if (!tmp[i].valid || !row_ok(&tmp[i])) return;  // all or nothing
  }
  memcpy(s_rows, tmp, (size_t)meta.total * sizeof(Row));
  s_total = meta.total;
  for (int i = 0; i < s_total; i++) {
    s_conf_flags[i] = s_rows[i].flags;
    s_conf_bri[i] = s_rows[i].bri;
  }
  s_sample = meta.sample != 0;
  s_fresh_at = meta.fresh_at;
  s_last_save = time(NULL);
}

static void maybe_save(void) {
  s_dirty = true;
  if (s_last_save == 0 || time(NULL) - s_last_save >= PERSIST_MIN_INTERVAL_S) save();
}

void model_init(void) {
  memset(s_rows, 0, sizeof(s_rows));
  s_total = 0;
  load();
  APP_LOG(APP_LOG_LEVEL_INFO, "model: loaded %d rows from persist", s_total);
}

void model_deinit(void) {
  if (s_dirty) save();
}

int model_total(void) { return s_total; }

const Row *model_row(int index) {
  if (index < 0 || index >= s_total || !s_rows[index].valid) return NULL;
  return &s_rows[index];
}

int model_index_of_key(int32_t key) {
  if (key == 0) return -1;
  for (int i = 0; i < s_total; i++) {
    if (s_rows[i].valid && s_rows[i].key == key) return i;
  }
  return -1;
}

bool model_has_rows(void) {
  for (int i = 0; i < s_total; i++) {
    if (s_rows[i].valid) return true;
  }
  return false;
}

int model_set_row(int index, int total, const Row *row) {
  if (total < 1 || total > MAX_ROWS || index < 0 || index >= total) return -1;
  if (!row_ok(row)) return -1;
  int change = 0;
  if (total != s_total) {
    for (int i = total; i < MAX_ROWS; i++) s_rows[i].valid = 0;
    s_total = total;
    change |= CHANGE_STRUCTURE;
  }
  Row next = *row;
  next.valid = 1;
  Row *cur = &s_rows[index];
  if (!cur->valid || cur->kind != next.kind || cur->key != next.key) change |= CHANGE_STRUCTURE;
  else if (memcmp(cur, &next, sizeof(Row)) != 0) change |= CHANGE_ROWS;
  *cur = next;
  s_conf_flags[index] = row->flags;
  s_conf_bri[index] = row->bri;
  if (change) maybe_save();
  return change;
}

int model_set_status(uint8_t status) {
  if (status > STATUS_MAX) status = STATUS_ERROR;
  if (status == s_status) return 0;
  s_status = status;
  int change = CHANGE_STATUS | CHANGE_HEADER;
  if (status == STATUS_EMPTY && s_total > 0) {
    s_total = 0;
    s_dirty = false;
    persist_delete(PERSIST_KEY_VERSION);  // nothing to show next launch
    change |= CHANGE_STRUCTURE;
  }
  return change;
}

uint8_t model_status(void) { return s_status; }

int model_set_sample(bool sample) {
  if (sample == s_sample) return 0;
  s_sample = sample;
  return CHANGE_HEADER;
}
bool model_is_sample(void) { return s_sample; }

int model_mark_fresh(int32_t age_sec) {
  if (age_sec < 0) age_sec = 0;
  if (age_sec > 86400) age_sec = 86400;
  time_t now = time(NULL);
  bool was = model_is_stale(now);
  time_t t = now - age_sec;
  if (t > s_fresh_at) {
    s_fresh_at = t;
    if (s_total > 0) s_dirty = true;  // saved with the next throttled write or at exit
  }
  return model_is_stale(now) != was ? CHANGE_HEADER : 0;
}

bool model_is_stale(time_t now) {
  return model_has_rows() && (s_fresh_at == 0 || now - s_fresh_at > STALE_AFTER_S);
}

int model_age_minutes(time_t now) {
  if (s_fresh_at == 0 || now <= s_fresh_at) return 0;
  time_t m = (now - s_fresh_at) / 60;
  return m > 999 ? 999 : (int)m;
}

int model_apply_optimistic(int32_t key, int op, int value) {
  int i = model_index_of_key(key);
  if (i < 0) return 0;
  const uint8_t old_flags = s_rows[i].flags, old_bri = s_rows[i].bri;
  Row *r = &s_rows[i];
  if (op == OP_POWER) {
    if (value) r->flags |= FLAG_ON; else r->flags &= (uint8_t)~FLAG_ON;
    if (!value) r->bri = 0;
  } else if (op == OP_BRIGHTNESS && value >= 0 && value <= 100) {
    r->bri = (uint8_t)value;
    if (value > 0) r->flags |= FLAG_ON; else r->flags &= (uint8_t)~FLAG_ON;
  }
  return (r->flags != old_flags || r->bri != old_bri) ? CHANGE_ROWS : 0;
}

int model_rollback(int32_t key) {
  int i = model_index_of_key(key);
  if (i < 0) return 0;
  if (s_rows[i].flags == s_conf_flags[i] && s_rows[i].bri == s_conf_bri[i]) return 0;
  s_rows[i].flags = s_conf_flags[i];
  s_rows[i].bri = s_conf_bri[i];
  return CHANGE_ROWS;
}

int model_set_connected(bool connected) {
  if (connected == s_connected) return 0;
  s_connected = connected;
  return CHANGE_HEADER;
}

bool model_is_connected(void) { return s_connected; }

bool model_shows_setup(void) {
  switch (s_status) {
    case STATUS_NO_PLUGIN:
    case STATUS_NOT_PAIRED:
    case STATUS_NO_PERMISSION:
    case STATUS_NO_API:
    case STATUS_EMPTY:
      return true;
    default:
      return !model_has_rows();
  }
}
