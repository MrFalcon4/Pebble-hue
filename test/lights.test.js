'use strict';
var test = require('node:test');
var assert = require('node:assert');
var L = require('../src/pkjs/lights');
var prop = require('./helpers').prop;

function bytes(s) { return Buffer.byteLength(s, 'utf8'); }

test('reads a Hue light instance', function () {
  var e = L.entryFromInstance(L.KIND.LIGHT, { instanceId: '3', properties: prop('Floor lamp', true, 64) });
  assert.deepStrictEqual(e, { kind: 2, id: '3', key: L.keyFor(2, '3'), name: 'Floor lamp', on: true, reachable: true, bri: 64 });
});

test('unreachable light: "--" short text', function () {
  var e = L.entryFromInstance(L.KIND.LIGHT, { instanceId: '5', properties: prop('X', false, 0, false) });
  assert.strictEqual(e.reachable, false);
  assert.strictEqual(L.flagsOf(e) & L.FLAG.REACHABLE, 0);
});

test('off forces brightness 0; brightness optional', function () {
  var p = prop('A', false, 0);
  p.brightness = { numericValue: { value: 55 } };
  assert.strictEqual(L.entryFromInstance(1, { instanceId: '1', properties: p }).bri, 0);
  var q = prop('B', true, 0);
  delete q.brightness;
  var e = L.entryFromInstance(1, { instanceId: '1', properties: q });
  assert.strictEqual(e.bri, null);
  assert.strictEqual(L.flagsOf(e) & L.FLAG.HAS_BRI, 0);
});

test('rejects junk instances and bad types', function () {
  var junk = [null, 7, 'x', {}, { instanceId: '1' }, { instanceId: '', properties: prop('a', true, 1) },
    { instanceId: {}, properties: prop('a', true, 1) },
    { instanceId: 'a\u0000b', properties: prop('a', true, 1) },
    { instanceId: new Array(70).join('x'), properties: prop('a', true, 1) },
    { instanceId: '1', properties: { name: { shortText: { text: 'n' } }, on: { boolean: { value: 'yes' } } } },
    { instanceId: '1', properties: { on: { shortText: { text: 'On' } } } }];
  junk.forEach(function (j) { assert.strictEqual(L.entryFromInstance(2, j), null, JSON.stringify(j)); });
});

test('numeric instanceId accepted as string', function () {
  assert.strictEqual(L.entryFromInstance(2, { instanceId: 4, properties: prop('a', true, 1) }).id, '4');
});

test('brightness clamped, rounded, non-finite ignored', function () {
  function bri(v) {
    var p = prop('a', true, 0);
    p.brightness = { numericValue: { value: v } };
    return L.entryFromInstance(2, { instanceId: '1', properties: p }).bri;
  }
  assert.strictEqual(bri(150), 100);
  assert.strictEqual(bri(-4), 0);
  assert.strictEqual(bri(49.6), 50);
  assert.strictEqual(bri(NaN), null);
  assert.strictEqual(bri(Infinity), null);
  assert.strictEqual(bri('80'), null);
});

test('names: control/bidi chars stripped, UTF-8 capped without splitting', function () {
  var e = L.entryFromInstance(2, { instanceId: '1', properties: prop('Ki\u0007tch\u202Een\n  lamp', true, 1) });
  assert.strictEqual(e.name, 'Ki tch en lamp');
  var long = L.entryFromInstance(2, { instanceId: '1', properties: prop('Ñandú ' + new Array(30).join('é') + '😀', true, 1) });
  assert.ok(bytes(long.name) <= L.NAME_MAX_BYTES);
  assert.ok(!/\uFFFD/.test(Buffer.from(long.name, 'utf8').toString('utf8')));
  var emoji = L.truncateUtf8('ab😀', 5);
  assert.strictEqual(emoji, 'ab');
  assert.strictEqual(L.truncateUtf8('a\uD800b', 10), 'ab');
});

test('missing or non-string name falls back', function () {
  var p = prop('x', true, 1);
  p.name = { shortText: { text: 42 } };
  assert.strictEqual(L.entryFromInstance(1, { instanceId: '9', properties: p }).name, 'Room 9');
  assert.strictEqual(L.entryFromInstance(0, { instanceId: '0', properties: p }).name, 'Home');
});

test('caps per kind, drops duplicates, keeps plugin order', function () {
  var list = [];
  for (var i = 0; i < 40; i++) list.push({ instanceId: String(i), properties: prop('L' + i, true, 1) });
  list.splice(1, 0, { instanceId: '0', properties: prop('dup', true, 1) });
  var lights = L.entriesFromEnvelope(L.KIND.LIGHT, { instances: list });
  assert.strictEqual(lights.length, 32);
  assert.strictEqual(lights[0].name, 'L0');
  assert.strictEqual(lights[1].name, 'L1');
  assert.strictEqual(L.entriesFromEnvelope(L.KIND.ROOM, { instances: list }).length, 15);
  assert.strictEqual(L.entriesFromEnvelope(L.KIND.HOME, { instances: list }).length, 1);
  assert.deepStrictEqual(L.entriesFromEnvelope(2, null), []);
  assert.deepStrictEqual(L.entriesFromEnvelope(2, { instances: 'nope' }), []);
});

test('combine: home, rooms, lights; capped at MAX_ROWS', function () {
  var mk = function (kind, n) {
    var out = [];
    for (var i = 0; i < n; i++) out.push(L.entryFromInstance(kind, { instanceId: String(i), properties: prop('x', true, 1) }));
    return out;
  };
  var rows = L.combine([mk(0, 1), mk(1, 15), mk(2, 32)]);
  assert.strictEqual(rows.length, 48);
  assert.strictEqual(rows[0].kind, 0);
  assert.strictEqual(rows[1].kind, 1);
  assert.strictEqual(rows[47].kind, 2);
  // Same key twice (forced) -> later dropped.
  var a = mk(2, 1)[0];
  assert.strictEqual(L.combine([[], [], [a, a]]).length, 1);
});

test('keyFor is stable, positive, 31-bit and kind-specific', function () {
  var k = L.keyFor(2, '3');
  assert.strictEqual(k, L.keyFor(2, '3'));
  assert.notStrictEqual(k, L.keyFor(1, '3'));
  assert.ok(k > 0 && k <= 0x7fffffff);
});

test('row message fits the watch protocol', function () {
  var e = L.entryFromInstance(2, { instanceId: '3', properties: prop('Lamp', true, 70) });
  assert.deepStrictEqual(L.rowMessage(e, 4, 9), { cmd: 1, idx: 4, total: 9, key: e.key, kind: 2, name: 'Lamp', flags: 7, bri: 70 });
});

test('override: power and brightness, 0% means off', function () {
  var e = L.entryFromInstance(2, { instanceId: '3', properties: prop('Lamp', true, 70) });
  assert.strictEqual(L.withOverride(e, { on: false }).bri, 0);
  var b = L.withOverride(e, { bri: 0 });
  assert.strictEqual(b.on, false);
  assert.strictEqual(L.withOverride(e, { bri: 30 }).bri, 30);
  assert.strictEqual(e.bri, 70, 'original untouched');
});

test('status mapping for plugin errors', function () {
  assert.strictEqual(L.statusForError('AUTH_REQUIRED', true), L.STATUS.NOT_PAIRED);
  assert.strictEqual(L.statusForError('PERMISSION_DENIED', true), L.STATUS.NO_PERMISSION);
  assert.strictEqual(L.statusForError('PLUGIN_UNAVAILABLE', false), L.STATUS.NO_PLUGIN);
  assert.strictEqual(L.statusForError('PLUGIN_UNAVAILABLE', null), L.STATUS.NO_PLUGIN);
  assert.strictEqual(L.statusForError('PLUGIN_UNAVAILABLE', true), L.STATUS.UNREACHABLE);
  assert.strictEqual(L.statusForError('RATE_LIMITED', true), L.STATUS.ERROR);
});

test('parseAction validates key, op and value', function () {
  assert.deepStrictEqual(L.parseAction({ key: 5, op: 1, value: 1 }), { key: 5, op: 1, value: 1 });
  assert.deepStrictEqual(L.parseAction({ key: 5, op: 2, value: 40 }), { key: 5, op: 2, value: 40 });
  [null, {}, { key: 0, op: 1, value: 1 }, { key: -1, op: 1, value: 1 }, { key: 1.5, op: 1, value: 1 },
    { key: 2147483648, op: 1, value: 1 }, { key: 5, op: 1, value: 2 }, { key: 5, op: 2, value: 101 },
    { key: 5, op: 2, value: -1 }, { key: 5, op: 2, value: 4.5 }, { key: 5, op: 3, value: 1 }, { key: '5', op: 1, value: 1 }]
    .forEach(function (p) { assert.strictEqual(L.parseAction(p), null, JSON.stringify(p)); });
});

test('actionCall builds the Hue plugin arguments', function () {
  var room = L.entryFromInstance(1, { instanceId: '2', properties: prop('Bed', true, 10) });
  assert.deepStrictEqual(L.actionCall(room, L.OP.POWER, 0), { action: 'set_on', args: { item: 'room_lights', instanceId: '2', on: false } });
  var home = L.entryFromInstance(0, { instanceId: '0', properties: prop('Home', true, 10) });
  assert.deepStrictEqual(L.actionCall(home, L.OP.BRIGHTNESS, 30), { action: 'set_brightness', args: { item: 'home_lights', instanceId: '0', percent: 30 } });
});

test('toast text cleaned and capped', function () {
  var m = L.toastMessage('x\u0001' + new Array(60).join('y'));
  assert.ok(bytes(m.text) <= L.TEXT_MAX_BYTES);
  assert.strictEqual(L.toastMessage(42).text, 'Failed');
});
