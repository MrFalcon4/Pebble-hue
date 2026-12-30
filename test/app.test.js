'use strict';
var test = require('node:test');
var assert = require('node:assert');
var L = require('../src/pkjs/lights');
var createApp = require('../src/pkjs/app').createApp;
var h = require('./helpers');

var HUE = '6f9c1a44-3d1e-4b8a-9c2f-0d5e7a1b3c40';

function boot(opts) {
  opts = opts || {};
  var clock = h.createClock();
  var fake = h.createPebble({ plugins: opts.plugins === undefined ? [{ uuid: HUE }] : opts.plugins });
  if (opts.noApi) delete fake.P.subscribeToSource;
  var app = createApp({ Pebble: fake.P, target: { pluginUuid: HUE, sampleUuid: opts.sampleUuid || null },
    schedule: clock.schedule, cancel: clock.cancel, now: clock.now });
  app.start();
  return { clock: clock, fake: fake, app: app };
}

function envelope(list, uuid) {
  return { pluginUuid: uuid || HUE, validUntilMs: 0, instances: list };
}

function feed(b, opts) {
  opts = opts || {};
  b.fake.subs.home_lights.onData(envelope([{ instanceId: '0', properties: h.prop('Home', true, 55) }], opts.uuid));
  b.fake.subs.room_lights.onData(envelope([{ instanceId: '1', properties: h.prop('Living', true, 70) }], opts.uuid));
  b.fake.subs.light.onData(envelope([
    { instanceId: '1', properties: h.prop('Lamp', opts.lampOn !== false, 70) },
    { instanceId: '2', properties: h.prop('Porch', false, 0, false) }], opts.uuid));
}

function rows(sent) { return sent.filter(function (m) { return m.cmd === L.CMD.ROW; }); }
function tick() { return new Promise(function (r) { setImmediate(r); }); }

test('subscribes to the three items, pinned to the Hue plugin', function () {
  var b = boot();
  ['home_lights', 'room_lights', 'light'].forEach(function (item) {
    var s = b.fake.subs[item];
    assert.ok(s, item);
    assert.strictEqual(s.category, 'home');
    assert.strictEqual(s.plugin, HUE);
  });
});

test('sends status OK, rows in order and a beat, once', function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  var r = rows(b.fake.sent);
  assert.deepStrictEqual(r.map(function (m) { return [m.idx, m.kind, m.name, m.total]; }),
    [[0, 0, 'Home', 4], [1, 1, 'Living', 4], [2, 2, 'Lamp', 4], [3, 2, 'Porch', 4]]);
  assert.strictEqual(r[3].flags & L.FLAG.REACHABLE, 0);
  assert.ok(b.fake.sent.some(function (m) { return m.cmd === L.CMD.STATUS && m.status === L.STATUS.OK; }));
  assert.ok(b.fake.sent.some(function (m) { return m.cmd === L.CMD.BEAT && m.age === 0 && m.sample === 0; }));
  // Identical data again: no rows resent, no beat until the heartbeat interval.
  var n = b.fake.sent.length;
  feed(b);
  b.clock.advance(300);
  assert.strictEqual(b.fake.sent.length, n);
  b.clock.advance(50000);
  feed(b);
  b.clock.advance(300);
  assert.deepStrictEqual(b.fake.sent.slice(n).map(function (m) { return m.cmd; }), [L.CMD.BEAT]);
});

test('only the changed row is resent', function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  var n = b.fake.sent.length;
  feed(b, { lampOn: false });
  b.clock.advance(300);
  var r = rows(b.fake.sent.slice(n));
  assert.strictEqual(r.length, 1);
  assert.strictEqual(r[0].name, 'Lamp');
  assert.strictEqual(r[0].flags & L.FLAG.ON, 0);
});

test('waits for all three sources before the first send (up to 2 s)', function () {
  var b = boot();
  b.fake.subs.light.onData(envelope([{ instanceId: '1', properties: h.prop('Lamp', true, 70) }]));
  b.clock.advance(1000);
  assert.strictEqual(rows(b.fake.sent).length, 0);
  b.clock.advance(1100);
  assert.strictEqual(rows(b.fake.sent).length, 1);
});

test('hello resends everything', function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  var n = b.fake.sent.length;
  b.app.onAppMessage({ payload: { hello: 1 } });
  assert.strictEqual(rows(b.fake.sent.slice(n)).length, 4);
});

test('sample flag only for the configured fixture uuid', function () {
  var FIX = '290994a5-b06a-417e-b75f-a80ed573a96b';
  var b = boot({ sampleUuid: FIX });
  feed(b, { uuid: FIX });
  b.clock.advance(300);
  assert.ok(b.fake.sent.some(function (m) { return m.cmd === L.CMD.BEAT && m.sample === 1; }));
  var c = boot();
  feed(c, { uuid: FIX });
  c.clock.advance(300);
  assert.ok(c.fake.sent.every(function (m) { return m.sample !== 1; }));
});

test('plugin not installed -> NO_PLUGIN; installed but failing -> UNREACHABLE', function () {
  var b = boot({ plugins: [] });
  assert.strictEqual(b.fake.sent[0].status, L.STATUS.NO_PLUGIN);
  var c = boot();
  c.fake.subs.light.onError({ code: 'PLUGIN_UNAVAILABLE', message: 'no bridge found on this network' });
  assert.strictEqual(c.fake.sent[c.fake.sent.length - 1].status, L.STATUS.UNREACHABLE);
  c.fake.subs.light.onError({ code: 'AUTH_REQUIRED' });
  assert.strictEqual(c.fake.sent[c.fake.sent.length - 1].status, L.STATUS.NOT_PAIRED);
});

test('no plugin API -> NO_API', function () {
  var b = boot({ noApi: true });
  assert.strictEqual(b.fake.sent[0].status, L.STATUS.NO_API);
});

test('no data at all for 30 s -> status', function () {
  var b = boot({ plugins: undefined });
  b.clock.advance(30000);
  assert.strictEqual(b.fake.sent[b.fake.sent.length - 1].cmd, L.CMD.STATUS);
});

test('action: optimistic echo, invokeAction args, success keeps state', async function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  var lampKey = L.keyFor(2, '1');
  var n = b.fake.sent.length;
  b.app.onAppMessage({ payload: { key: lampKey, op: 2, value: 30 } });
  b.clock.advance(1);
  var inv = b.fake.invocations[0];
  assert.strictEqual(inv.args.plugin, HUE);
  assert.strictEqual(inv.args.action, 'set_brightness');
  assert.deepStrictEqual(inv.args.args, { item: 'light', instanceId: '1', percent: 30 });
  var echo = rows(b.fake.sent.slice(n));
  assert.strictEqual(echo.length, 1);
  assert.strictEqual(echo[0].bri, 30);
  inv.resolve({ ok: true, text: 'Set to 30%.', refreshed: ['home/light'] });
  await tick();
  // A poll that was already in flight (old 70%) must not flip it back.
  feed(b);
  b.clock.advance(300);
  var last = rows(b.fake.sent).filter(function (m) { return m.key === lampKey; }).pop();
  assert.strictEqual(last.bri, 30);
});

test('action failure: row rolled back and toast sent', async function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  var lampKey = L.keyFor(2, '1');
  b.app.onAppMessage({ payload: { key: lampKey, op: 1, value: 0 } });
  b.clock.advance(1);
  var n = b.fake.sent.length;
  b.fake.invocations[0].resolve({ ok: false, code: 'PLUGIN_UNAVAILABLE', message: 'request failed' });
  await tick();
  b.clock.advance(1);
  var after = b.fake.sent.slice(n);
  var row = rows(after).filter(function (m) { return m.key === lampKey; }).pop();
  assert.ok(row, 'row resent');
  assert.ok(row.flags & L.FLAG.ON, 'back on');
  assert.strictEqual(row.bri, 70);
  assert.ok(after.some(function (m) { return m.cmd === L.CMD.TOAST && m.text === "Can't reach the Hue bridge"; }));
});

test('action timeout: rolled back', async function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  var lampKey = L.keyFor(2, '1');
  b.app.onAppMessage({ payload: { key: lampKey, op: 1, value: 0 } });
  b.clock.advance(15001);
  var row = rows(b.fake.sent).filter(function (m) { return m.key === lampKey; }).pop();
  assert.ok(row.flags & L.FLAG.ON);
  assert.ok(b.fake.sent.some(function (m) { return m.cmd === L.CMD.TOAST && m.text === 'Hue took too long'; }));
});

test('malformed or unknown action is not invoked', function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  b.app.onAppMessage({ payload: { key: 'x', op: 1, value: 1 } });
  b.app.onAppMessage({ payload: { key: 12345, op: 1, value: 1 } });
  assert.strictEqual(b.fake.invocations.length, 0);
  assert.ok(b.fake.sent.some(function (m) { return m.cmd === L.CMD.TOAST && m.text === 'No longer listed'; }));
});

test('nacked rows are retried', function () {
  var b = boot();
  b.fake.P.nackNext = 1;
  feed(b);
  b.clock.advance(300);
  b.clock.advance(1000);
  assert.strictEqual(rows(b.fake.sent).length, 4);
});

test('rows shrink: total changes, all rows resent with the new total', function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  var n = b.fake.sent.length;
  b.fake.subs.light.onData(envelope([{ instanceId: '1', properties: h.prop('Lamp', true, 70) }]));
  b.clock.advance(300);
  var r = rows(b.fake.sent.slice(n));
  assert.deepStrictEqual(r.map(function (m) { return m.total; }), [3, 3, 3]);
});

test('empty home -> EMPTY status', function () {
  var b = boot();
  b.fake.subs.home_lights.onData(envelope([]));
  b.fake.subs.room_lights.onData(envelope([]));
  b.fake.subs.light.onData(envelope([]));
  b.clock.advance(300);
  assert.strictEqual(b.fake.sent[b.fake.sent.length - 1].status, L.STATUS.EMPTY);
});

function lastStatus(b) {
  var s = b.fake.sent.filter(function (m) { return m.cmd === L.CMD.STATUS; }).pop();
  return s && s.status;
}

test('PKJS restart: a fresh instance resubscribes and a hello gets every row again', function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  // The phone killed and restarted the JS: new context, new subscriptions.
  var c = boot();
  assert.ok(c.fake.subs.light && c.fake.subs.home_lights && c.fake.subs.room_lights);
  c.app.onAppMessage({ payload: { hello: 1 } });  // the watch's hello after reconnect
  feed(c);
  c.clock.advance(300);
  assert.strictEqual(rows(c.fake.sent).length, 4);
  assert.strictEqual(lastStatus(c), L.STATUS.OK);
});

test('not paired, then paired: recovers to OK without a relaunch', function () {
  var b = boot();
  b.fake.subs.light.onError({ code: 'AUTH_REQUIRED' });
  assert.strictEqual(lastStatus(b), L.STATUS.NOT_PAIRED);
  feed(b);
  b.clock.advance(300);
  assert.strictEqual(lastStatus(b), L.STATUS.OK);
  assert.strictEqual(rows(b.fake.sent).length, 4);
});

test('bridge unreachable keeps the rows, recovers to OK when data returns', function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  b.fake.subs.light.onError({ code: 'PLUGIN_UNAVAILABLE' });
  assert.strictEqual(lastStatus(b), L.STATUS.UNREACHABLE);
  var n = b.fake.sent.length;
  feed(b);
  b.clock.advance(300);
  assert.strictEqual(lastStatus(b), L.STATUS.OK);
  assert.strictEqual(rows(b.fake.sent.slice(n)).length, 0, 'unchanged rows are not resent');
});

test('plugin installed while running: NO_PLUGIN then data -> OK', function () {
  var b = boot({ plugins: [] });
  assert.strictEqual(lastStatus(b), L.STATUS.NO_PLUGIN);
  feed(b);
  b.clock.advance(300);
  assert.strictEqual(lastStatus(b), L.STATUS.OK);
});

test('action spam: one call in flight per light, only the latest value follows', async function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  var lampKey = L.keyFor(2, '1');
  for (var v = 10; v <= 100; v += 10) b.app.onAppMessage({ payload: { key: lampKey, op: 2, value: v } });
  b.clock.advance(1);
  assert.strictEqual(b.fake.invocations.length, 1, 'one in flight');
  b.fake.invocations[0].resolve({ ok: true });
  await tick();
  b.clock.advance(1);
  assert.strictEqual(b.fake.invocations.length, 2, 'then exactly one more');
  assert.strictEqual(b.fake.invocations[1].args.args.percent, 100);
});

test('identical repeated data sends nothing but an occasional beat', function () {
  var b = boot();
  feed(b);
  b.clock.advance(300);
  var n = b.fake.sent.length;
  for (var i = 0; i < 10; i++) { feed(b); b.clock.advance(3000); }  // 30 s of identical polls
  var extra = b.fake.sent.slice(n);
  assert.strictEqual(rows(extra).length, 0);
  assert.ok(extra.length <= 1, 'sent ' + extra.length);
});
