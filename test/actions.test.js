'use strict';
var test = require('node:test');
var assert = require('node:assert');
var L = require('../src/pkjs/lights');
var A = require('../src/pkjs/actions');
var h = require('./helpers');

function setup() {
  var clock = h.createClock();
  var calls = [];
  var failures = [];
  var changes = [];
  var actions = A.createActions({
    invoke: function (call) {
      var d = {};
      d.promise = new Promise(function (res, rej) { d.resolve = res; d.reject = rej; });
      d.call = call;
      calls.push(d);
      return d.promise;
    },
    schedule: clock.schedule, cancel: clock.cancel, now: clock.now,
    onChange: function (k) { changes.push(k); },
    onFailed: function (k, text, code) { failures.push({ key: k, text: text, code: code }); }
  });
  var lamp = L.entryFromInstance(2, { instanceId: '3', properties: h.prop('Lamp', true, 70) });
  return { clock: clock, calls: calls, failures: failures, changes: changes, actions: actions, lamp: lamp };
}

function tick() { return new Promise(function (r) { setImmediate(r); }); }

test('pending override shows the requested state', function () {
  var s = setup();
  s.actions.request(s.lamp, L.OP.POWER, 0);
  assert.deepStrictEqual(s.actions.overrideOf(s.lamp.key), { on: false });
  assert.deepStrictEqual(s.calls[0].call, { action: 'set_on', args: { item: 'light', instanceId: '3', on: false } });
});

test('failure rolls back and reports the plugin error', async function () {
  var s = setup();
  s.actions.request(s.lamp, L.OP.BRIGHTNESS, 20);
  s.calls[0].resolve({ ok: false, code: 'AUTH_REQUIRED', message: 'not paired' });
  await tick();
  assert.strictEqual(s.actions.overrideOf(s.lamp.key), null);
  assert.deepStrictEqual(s.failures, [{ key: s.lamp.key, text: 'Pair Hue in the Pebble app', code: 'AUTH_REQUIRED' }]);
});

test('rejected promise counts as failure', async function () {
  var s = setup();
  s.actions.request(s.lamp, L.OP.POWER, 1);
  s.calls[0].reject(new Error('boom'));
  await tick();
  assert.strictEqual(s.actions.overrideOf(s.lamp.key), null);
  assert.strictEqual(s.failures[0].code, 'UNKNOWN');
});

test('timeout rolls back; a late success is ignored', async function () {
  var s = setup();
  s.actions.request(s.lamp, L.OP.POWER, 0);
  s.clock.advance(A.TIMEOUT_MS);
  assert.strictEqual(s.actions.overrideOf(s.lamp.key), null);
  assert.strictEqual(s.failures[0].code, 'TIMEOUT');
  s.calls[0].resolve({ ok: true });
  await tick();
  assert.strictEqual(s.actions.overrideOf(s.lamp.key), null, 'late reply ignored');
  assert.strictEqual(s.failures.length, 1);
  assert.strictEqual(s.actions.busy(s.lamp.key), false);
});

test('success keeps the override until fresh data, then drops it', async function () {
  var s = setup();
  s.actions.request(s.lamp, L.OP.BRIGHTNESS, 30);
  s.calls[0].resolve({ ok: true, text: 'Set to 30%.' });
  await tick();
  assert.deepStrictEqual(s.actions.overrideOf(s.lamp.key), { bri: 30 });
  s.actions.dataArrived();                    // too soon: may be a stale poll
  assert.deepStrictEqual(s.actions.overrideOf(s.lamp.key), { bri: 30 });
  s.clock.advance(A.SETTLE_MS);
  s.actions.dataArrived();
  assert.strictEqual(s.actions.overrideOf(s.lamp.key), null);
});

test('settled override expires even without data', async function () {
  var s = setup();
  s.actions.request(s.lamp, L.OP.POWER, 0);
  s.calls[0].resolve({ ok: true });
  await tick();
  s.clock.advance(A.SETTLED_MAX_MS + 1);
  assert.strictEqual(s.actions.overrideOf(s.lamp.key), null);
});

test('latest wins: one call in flight per target, newest waiting one runs next', async function () {
  var s = setup();
  s.actions.request(s.lamp, L.OP.BRIGHTNESS, 30);
  s.actions.request(s.lamp, L.OP.BRIGHTNESS, 40);
  s.actions.request(s.lamp, L.OP.BRIGHTNESS, 50);
  assert.strictEqual(s.calls.length, 1);
  assert.deepStrictEqual(s.actions.overrideOf(s.lamp.key), { bri: 50 });
  s.calls[0].resolve({ ok: true });
  await tick();
  assert.strictEqual(s.calls.length, 2);
  assert.strictEqual(s.calls[1].call.args.percent, 50);
  // First failing while a newer one waits must not roll back the newer state.
  s.actions.request(s.lamp, L.OP.BRIGHTNESS, 60);
  s.calls[1].resolve({ ok: false, code: 'PLUGIN_UNAVAILABLE' });
  await tick();
  assert.deepStrictEqual(s.actions.overrideOf(s.lamp.key), { bri: 60 });
  assert.strictEqual(s.calls[2].call.args.percent, 60);
});

test('invoke throwing or returning a non-promise fails cleanly', function () {
  var clock = h.createClock();
  var failures = [];
  var a = A.createActions({
    invoke: function () { throw new Error('no'); },
    schedule: clock.schedule, cancel: clock.cancel, now: clock.now,
    onFailed: function (k, t, c) { failures.push(c); }
  });
  var lamp = L.entryFromInstance(2, { instanceId: '3', properties: h.prop('Lamp', true, 70) });
  a.request(lamp, L.OP.POWER, 0);
  assert.deepStrictEqual(failures, ['UNKNOWN']);
  assert.strictEqual(a.overrideOf(lamp.key), null);
  assert.strictEqual(clock.pending(), 0, 'timeout timer cancelled');
});
