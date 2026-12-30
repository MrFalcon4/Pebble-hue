// Pure helpers for Hue Lights: turn plugin envelopes for home/home_lights,
// home/room_lights and home/light into bounded, clean rows, and rows into
// AppMessage dictionaries. No Pebble globals, so this runs under plain Node.

'use strict';

var KIND = { HOME: 0, ROOM: 1, LIGHT: 2 };
var ITEM_OF_KIND = ['home_lights', 'room_lights', 'light'];

// Caps per kind; the total must stay <= MAX_ROWS in src/c/model.h.
var MAX_PER_KIND = [1, 15, 32];
var MAX_ROWS = 48;

// Byte budget excluding the NUL terminator: Row.name is char[24] in C.
var NAME_MAX_BYTES = 23;
var TEXT_MAX_BYTES = 39;    // toast text, char[40] in C
var ID_MAX_CHARS = 64;      // instanceIds longer than this are rejected

var FLAG = { ON: 1, REACHABLE: 2, HAS_BRI: 4 };

// Phone -> watch commands (mirrored in src/c/protocol.h).
var CMD = { ROW: 1, STATUS: 2, BEAT: 3, TOAST: 4 };
// Watch -> phone ops.
var OP = { POWER: 1, BRIGHTNESS: 2 };

// Watch statuses (mirrored in src/c/protocol.h).
var STATUS = {
  OK: 0,
  LOADING: 1,
  NO_PLUGIN: 2,
  NOT_PAIRED: 3,
  NO_PERMISSION: 4,
  UNREACHABLE: 5,
  EMPTY: 6,
  NO_API: 7,
  ERROR: 8
};

// C0/C1 controls, soft hyphen, zero-width, line/paragraph separators,
// bidi controls and BOM.
var UNSAFE_CLASS = '[\\u0000-\\u001F\\u007F-\\u009F\\u00AD\\u200B-\\u200F\\u2028-\\u202E\\u2060-\\u206F\\uFEFF]';
var UNSAFE_CHARS = new RegExp(UNSAFE_CLASS, 'g');
var HAS_UNSAFE = new RegExp(UNSAFE_CLASS);

function utf8Length(codePoint) {
  if (codePoint < 0x80) return 1;
  if (codePoint < 0x800) return 2;
  if (codePoint < 0x10000) return 3;
  return 4;
}

/** Cuts `text` to at most `maxBytes` UTF-8 bytes, never splitting a character. */
function truncateUtf8(text, maxBytes) {
  var out = '';
  var used = 0;
  for (var i = 0; i < text.length; i++) {
    var code = text.charCodeAt(i);
    var chunk = text.charAt(i);
    if (code >= 0xD800 && code <= 0xDBFF && i + 1 < text.length) {
      var low = text.charCodeAt(i + 1);
      if (low >= 0xDC00 && low <= 0xDFFF) {
        code = ((code - 0xD800) << 10) + (low - 0xDC00) + 0x10000;
        chunk = text.substr(i, 2);
        i++;
      } else {
        continue;  // lone high surrogate
      }
    } else if (code >= 0xD800 && code <= 0xDFFF) {
      continue;  // lone surrogate
    }
    var size = utf8Length(code);
    if (used + size > maxBytes) break;
    out += chunk;
    used += size;
  }
  return out;
}

/** A clean, length-capped string, or '' if `value` isn't a string. */
function cleanText(value, maxBytes) {
  if (typeof value !== 'string') return '';
  var text = value.replace(UNSAFE_CHARS, ' ').replace(/\s+/g, ' ').trim();
  return truncateUtf8(text, maxBytes);
}

function shapeText(property) {
  if (!property || typeof property !== 'object') return null;
  var s = property.shortText;
  if (s && typeof s === 'object' && typeof s.text === 'string') return s.text;
  return null;
}

function shapeBool(property) {
  if (!property || typeof property !== 'object') return null;
  var b = property.boolean;
  if (b && typeof b === 'object' && typeof b.value === 'boolean') return b.value;
  return null;
}

function shapeNumber(property) {
  if (!property || typeof property !== 'object') return null;
  var n = property.numericValue;
  if (n && typeof n === 'object' && typeof n.value === 'number' && isFinite(n.value)) return n.value;
  return null;
}

/** 0..100 integer, or null. */
function clampPercent(value) {
  if (typeof value !== 'number' || !isFinite(value)) return null;
  return Math.max(0, Math.min(100, Math.round(value)));
}

/** FNV-1a over the UTF-16 code units, folded to 31 bits, never 0. */
function keyFor(kind, instanceId) {
  var s = kind + ':' + instanceId;
  var h = 0x811c9dc5;
  for (var i = 0; i < s.length; i++) {
    h ^= s.charCodeAt(i);
    h = Math.imul(h, 0x01000193);
  }
  return (h >>> 1) || 1;
}

function validId(id) {
  if (typeof id === 'number' && isFinite(id)) id = String(id);
  if (typeof id !== 'string') return null;
  if (id.length === 0 || id.length > ID_MAX_CHARS) return null;
  if (HAS_UNSAFE.test(id)) return null;
  return id;
}

/**
 * One plugin instance -> entry { kind, id, key, name, on, reachable, bri } or null.
 * `on` must be a boolean; brightness is optional (null when absent).
 */
function entryFromInstance(kind, instance) {
  if (!instance || typeof instance !== 'object') return null;
  var id = validId(instance.instanceId);
  if (id === null) return null;
  var p = instance.properties;
  if (!p || typeof p !== 'object') return null;
  var on = shapeBool(p.on);
  if (on === null) return null;
  var fallback = kind === KIND.HOME ? 'Home' : (kind === KIND.ROOM ? 'Room ' : 'Light ') + id;
  var name = cleanText(shapeText(p.name), NAME_MAX_BYTES) || cleanText(fallback, NAME_MAX_BYTES);
  // The Hue plugin marks an unreachable light by giving `on` the short text "--".
  var reachable = shapeText(p.on) !== '--';
  var bri = clampPercent(shapeNumber(p.brightness));
  if (!on && bri !== null) bri = 0;
  return {
    kind: kind,
    id: id,
    key: keyFor(kind, id),
    name: name,
    on: on,
    reachable: reachable,
    bri: bri
  };
}

/** Envelope for one kind -> capped list of entries, plugin order, no duplicate ids. */
function entriesFromEnvelope(kind, envelope) {
  var instances = envelope && Array.isArray(envelope.instances) ? envelope.instances : [];
  var seen = {};
  var out = [];
  var cap = MAX_PER_KIND[kind];
  for (var i = 0; i < instances.length && out.length < cap; i++) {
    var e = entryFromInstance(kind, instances[i]);
    if (!e || seen[e.id]) continue;
    seen[e.id] = true;
    out.push(e);
  }
  return out;
}

/**
 * Home, then rooms, then lights, at most MAX_ROWS. Entries whose key collides
 * with an earlier one are dropped, so a key always names exactly one thing.
 */
function combine(byKind) {
  var keys = {};
  var out = [];
  for (var k = 0; k < 3; k++) {
    var list = (byKind && byKind[k]) || [];
    for (var i = 0; i < list.length && out.length < MAX_ROWS; i++) {
      if (keys[list[i].key]) continue;
      keys[list[i].key] = true;
      out.push(list[i]);
    }
  }
  return out;
}

/** Apply an optimistic override { on?, bri? } to a copy of an entry. */
function withOverride(entry, override) {
  if (!override) return entry;
  var e = {};
  Object.keys(entry).forEach(function (k) { e[k] = entry[k]; });
  if (typeof override.on === 'boolean') e.on = override.on;
  if (typeof override.bri === 'number') {
    e.bri = override.bri;
    e.on = override.bri > 0;
  }
  if (!e.on && e.bri !== null) e.bri = 0;
  return e;
}

function flagsOf(entry) {
  var f = 0;
  if (entry.on) f |= FLAG.ON;
  if (entry.reachable) f |= FLAG.REACHABLE;
  if (entry.bri !== null) f |= FLAG.HAS_BRI;
  return f;
}

function rowMessage(entry, index, total) {
  return {
    cmd: CMD.ROW,
    idx: index,
    total: total,
    key: entry.key,
    kind: entry.kind,
    name: entry.name,
    flags: flagsOf(entry),
    bri: entry.bri === null ? 0 : entry.bri
  };
}

function statusMessage(status, sample) {
  return { cmd: CMD.STATUS, status: status, sample: sample ? 1 : 0 };
}

function beatMessage(ageSec, sample) {
  return { cmd: CMD.BEAT, age: Math.max(0, Math.min(86400, Math.floor(ageSec))), sample: sample ? 1 : 0 };
}

function toastMessage(text) {
  return { cmd: CMD.TOAST, text: cleanText(text, TEXT_MAX_BYTES) || 'Failed' };
}

/** Plugin error code -> watch status. `installed` is true/false/null (unknown). */
function statusForError(code, installed) {
  switch (code) {
    case 'AUTH_REQUIRED': return STATUS.NOT_PAIRED;
    case 'PERMISSION_DENIED': return STATUS.NO_PERMISSION;
    case 'PLUGIN_UNAVAILABLE':
      // The host says this when no plugin serves the item, and the Hue plugin
      // says it when the bridge can't be reached. Tell them apart if we can.
      return installed === true ? STATUS.UNREACHABLE : STATUS.NO_PLUGIN;
    case 'TIMEOUT': return installed === false ? STATUS.NO_PLUGIN : STATUS.UNREACHABLE;
    default: return STATUS.ERROR;
  }
}

var ACTION_ERROR_TEXT = {
  AUTH_REQUIRED: 'Pair Hue in the Pebble app',
  PERMISSION_DENIED: 'Allow light control in Pebble app',
  PLUGIN_UNAVAILABLE: "Can't reach the Hue bridge",
  RATE_LIMITED: 'Busy, try again',
  TIMEOUT: 'Hue took too long',
  INVALID_ARGS: 'Hue rejected that',
  INVALID_REQUEST: 'Hue rejected that'
};

function actionErrorText(code) {
  return ACTION_ERROR_TEXT[code] || 'Hue: failed';
}

/** Validates a watch action payload. Returns { key, op, value } or null. */
function parseAction(payload) {
  if (!payload || typeof payload !== 'object') return null;
  var key = payload.key, op = payload.op, value = payload.value;
  if (typeof key !== 'number' || !isFinite(key) || key <= 0 || key > 0x7fffffff || Math.floor(key) !== key) return null;
  if (op === OP.POWER) {
    if (value !== 0 && value !== 1) return null;
    return { key: key, op: op, value: value };
  }
  if (op === OP.BRIGHTNESS) {
    if (typeof value !== 'number' || !isFinite(value) || Math.floor(value) !== value) return null;
    if (value < 0 || value > 100) return null;
    return { key: key, op: op, value: value };
  }
  return null;
}

/** Plugin action call for an op on an entry. */
function actionCall(entry, op, value) {
  var item = ITEM_OF_KIND[entry.kind];
  if (op === OP.POWER) return { action: 'set_on', args: { item: item, instanceId: entry.id, on: value === 1 } };
  return { action: 'set_brightness', args: { item: item, instanceId: entry.id, percent: value } };
}

function overrideFor(op, value) {
  return op === OP.POWER ? { on: value === 1 } : { bri: value };
}

module.exports = {
  KIND: KIND,
  ITEM_OF_KIND: ITEM_OF_KIND,
  MAX_PER_KIND: MAX_PER_KIND,
  MAX_ROWS: MAX_ROWS,
  NAME_MAX_BYTES: NAME_MAX_BYTES,
  TEXT_MAX_BYTES: TEXT_MAX_BYTES,
  FLAG: FLAG,
  CMD: CMD,
  OP: OP,
  STATUS: STATUS,
  cleanText: cleanText,
  truncateUtf8: truncateUtf8,
  keyFor: keyFor,
  entryFromInstance: entryFromInstance,
  entriesFromEnvelope: entriesFromEnvelope,
  combine: combine,
  withOverride: withOverride,
  flagsOf: flagsOf,
  rowMessage: rowMessage,
  statusMessage: statusMessage,
  beatMessage: beatMessage,
  toastMessage: toastMessage,
  statusForError: statusForError,
  actionErrorText: actionErrorText,
  parseAction: parseAction,
  actionCall: actionCall,
  overrideFor: overrideFor
};
