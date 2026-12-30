'use strict';
// Fuzzes what comes from outside: plugin envelopes (garbage, wrong types,
// huge lists, odd unicode), plugin errors, and AppMessages from the watch.
// Nothing may throw, and every message to the watch must be in range.
var test = require('node:test');
var assert = require('node:assert');
var L = require('../src/pkjs/lights');
var createApp = require('../src/pkjs/app').createApp;
var h = require('./helpers');

var HUE = '6f9c1a44-3d1e-4b8a-9c2f-0d5e7a1b3c40';

var seed = 20261202;
function rnd() { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed / 0x7fffffff; }
function pick(a) { return a[Math.floor(rnd() * a.length)]; }

var WEIRD_STRINGS = ['', ' ', 'Kitchen', '\u0000\u0001\u001f', '\ud83d\udca1 Lamp', '\ud800', '\udfff alone',
  'e\u0301\u0301\u0301', '\u202eevil', 'a'.repeat(5000), '\u00e9'.repeat(40), '\ud83d\udc68\u200d\ud83d\udc69\u200d\ud83d\udc67'.repeat(5),
  '\n\r\t', '<script>', '0', '-1', 'NaN', '__proto__', 'constructor'];

function junk(depth) {
  var r = rnd();
  if (depth > 3 || r < 0.35) {
    return pick([null, undefined, true, false, 0, -1, 1e308, -1e308, NaN, Infinity, 101, 50.5, -0, '50',
      pick(WEIRD_STRINGS), [], {}, function () {}, Symbol('s')]);
  }
  if (r < 0.6) {
    var arr = [];
    for (var i = Math.floor(rnd() * 5); i > 0; i--) arr.push(junk(depth + 1));
    return arr;
  }
  var o = {};
  var keys = ['name', 'on', 'brightness', 'shortText', 'text', 'boolean', 'value', 'numericValue', 'instanceId',
    'properties', 'instances', 'pluginUuid', 'x', '__proto__'];
  for (var j = Math.floor(rnd() * 5); j > 0; j--) {
    // Own properties, so even '__proto__' is plain data, as JSON.parse would make it.
    Object.defineProperty(o, pick(keys), { value: junk(depth + 1), enumerable: true, configurable: true, writable: true });
  }
  return o;
}

function plausibleInstance(i) {
  // Mostly-valid shapes with random corruption, so validation paths past the first check are reached.
  var p = h.prop(pick(WEIRD_STRINGS), rnd() < 0.5, Math.floor(rnd() * 140) - 20, rnd() < 0.8);
  if (rnd() < 0.2) p.on.boolean.value = junk(1);
  if (rnd() < 0.2) p.brightness.numericValue.value = junk(1);
  if (rnd() < 0.3) p[pick(['name', 'on', 'brightness'])] = junk(1);
  var id = rnd() < 0.8 ? String(i % 50) : junk(1);
  return rnd() < 0.1 ? junk(0) : { instanceId: id, properties: rnd() < 0.05 ? junk(0) : p };
}

function envelope(n) {
  var list = [];
  for (var i = 0; i < n; i++) list.push(plausibleInstance(i));
  var r = rnd();
  if (r < 0.05) return junk(0);
  if (r < 0.1) return { pluginUuid: HUE, instances: junk(1) };
  return { pluginUuid: rnd() < 0.9 ? HUE : junk(1), validUntilMs: 0, instances: list };
}

function utf8Bytes(s) { return Buffer.byteLength(s, 'utf8'); }

function assertWatchMessage(m) {
  assert.ok(m && typeof m === 'object', 'message is an object');
  Object.keys(m).forEach(function (k) {
    var v = m[k];
    assert.ok(typeof v === 'number' || typeof v === 'string', k + ' has a sendable type');
    if (typeof v === 'number') assert.ok(Number.isInteger(v) && Math.abs(v) <= 0x7fffffff, k + '=' + v);
  });
  if (m.cmd === L.CMD.ROW) {
    assert.ok(m.total >= 1 && m.total <= L.MAX_ROWS, 'total ' + m.total);
    assert.ok(m.idx >= 0 && m.idx < m.total, 'idx');
    assert.ok(m.key > 0, 'key');
    assert.ok(m.kind >= 0 && m.kind <= 2, 'kind');
    assert.ok(m.flags >= 0 && m.flags <= 7, 'flags');
    assert.ok(m.bri >= 0 && m.bri <= 100, 'bri');
    assert.ok(m.name.length > 0 && utf8Bytes(m.name) <= L.NAME_MAX_BYTES, 'name bytes ' + utf8Bytes(m.name));
    assert.ok(!/[\u0000-\u001f\u007f]/.test(m.name), 'no control chars');
    assert.ok(!/[\ud800-\udfff]/.test(m.name.replace(/[\ud800-\udbff][\udc00-\udfff]/g, '')), 'no lone surrogates');
  } else if (m.cmd === L.CMD.TOAST) {
    assert.ok(utf8Bytes(m.text) <= L.TEXT_MAX_BYTES);
  } else if (m.cmd === L.CMD.STATUS) {
    assert.ok(m.status >= 0 && m.status <= 8);
  }
}

test('entriesFromEnvelope never throws on garbage and respects caps', function () {
  for (var iter = 0; iter < 3000; iter++) {
    var kind = Math.floor(rnd() * 3);
    var env = envelope(Math.floor(rnd() * 60));
    var out = L.entriesFromEnvelope(kind, env);
    assert.ok(Array.isArray(out));
    assert.ok(out.length <= L.MAX_PER_KIND[kind]);
    out.forEach(function (e, i) {
      assertWatchMessage(L.rowMessage(e, i, Math.max(out.length, 1)));
    });
  }
});

test('a 10,000-instance list is capped quickly', function () {
  var list = [];
  for (var i = 0; i < 10000; i++) list.push({ instanceId: String(i), properties: h.prop('L' + i, true, 40) });
  var t0 = process.hrtime.bigint();
  var out = L.entriesFromEnvelope(L.KIND.LIGHT, { pluginUuid: HUE, instances: list });
  var ms = Number(process.hrtime.bigint() - t0) / 1e6;
  assert.strictEqual(out.length, L.MAX_PER_KIND[L.KIND.LIGHT]);
  assert.ok(ms < 200, 'took ' + ms + ' ms');
});

test('the whole app survives random plugin data, errors and watch messages', async function () {
  var clock = h.createClock();
  var fake = h.createPebble({ plugins: [{ uuid: HUE }] });
  var app = createApp({ Pebble: fake.P, target: { pluginUuid: HUE, sampleUuid: null },
    schedule: clock.schedule, cancel: clock.cancel, now: clock.now });
  app.start();
  var items = ['home_lights', 'room_lights', 'light'];
  var codes = ['PLUGIN_UNAVAILABLE', 'AUTH_REQUIRED', 'PERMISSION_DENIED', 'RATE_LIMITED', 'TIMEOUT',
    'INVALID_REQUEST', 'UNKNOWN', 'INVALID_ARGS', 'WHATEVER'];
  for (var iter = 0; iter < 4000; iter++) {
    var r = rnd();
    var sub = fake.subs[pick(items)];
    if (r < 0.5) sub.onData(envelope(Math.floor(rnd() * (rnd() < 0.02 ? 2000 : 40))));
    else if (r < 0.6) sub.onError(rnd() < 0.7 ? { code: pick(codes) } : junk(0));
    else if (r < 0.75) app.onAppMessage({ payload: rnd() < 0.5 ? { key: junk(1), op: junk(1), value: junk(1) } : junk(0) });
    else if (r < 0.8) app.onAppMessage(junk(0));
    else if (r < 0.85) {
      // Act on a row the watch really has.
      var rowMsgs = fake.sent.filter(function (m) { return m.cmd === L.CMD.ROW; });
      if (rowMsgs.length) {
        var m = pick(rowMsgs);
        app.onAppMessage({ payload: { key: m.key, op: pick([1, 2]), value: Math.floor(rnd() * 101) % 2 } });
      }
    } else if (r < 0.9) {
      var inv = fake.invocations.shift();
      if (inv) (rnd() < 0.5 ? inv.resolve(junk(0)) : inv.reject(rnd() < 0.5 ? { code: pick(codes) } : junk(0)));
    } else if (r < 0.92) {
      fake.P.nackNext = Math.floor(rnd() * 8);
    } else if (r < 0.94) {
      app.onAppMessage({ payload: { hello: 1 } });
    } else {
      clock.advance(Math.floor(rnd() * 20000));
    }
    if (iter % 200 === 0) await new Promise(function (res) { setImmediate(res); });
  }
  clock.advance(120000);
  await new Promise(function (res) { setImmediate(res); });
  clock.advance(120000);
  assert.ok(fake.sent.length > 100, 'sent ' + fake.sent.length);
  fake.sent.forEach(assertWatchMessage);
  assert.ok(app._state().queue.length <= 60, 'queue bounded: ' + app._state().queue.length);
});
