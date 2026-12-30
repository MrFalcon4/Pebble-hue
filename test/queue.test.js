'use strict';
var test = require('node:test');
var assert = require('node:assert');
var createQueue = require('../src/pkjs/queue').createQueue;
var createClock = require('./helpers').createClock;

function harness() {
  var clock = createClock();
  var calls = [];
  var q = createQueue(function (m, ack, nack) { calls.push({ m: m, ack: ack, nack: nack }); }, function () {}, clock.schedule);
  return { clock: clock, calls: calls, q: q };
}

test('one in flight, next after ack', function () {
  var h = harness();
  h.q.enqueue('a', 1);
  h.q.enqueue('b', 2);
  assert.strictEqual(h.calls.length, 1);
  h.calls[0].ack();
  assert.strictEqual(h.calls.length, 2);
  assert.strictEqual(h.calls[1].m, 2);
});

test('same id replaces a queued item in place', function () {
  var h = harness();
  h.q.enqueue('a', 1);      // in flight
  h.q.enqueue('row:1', 'old');
  h.q.enqueue('row:2', 'x');
  h.q.enqueue('row:1', 'new');
  assert.deepStrictEqual(h.q.ids(), ['row:1', 'row:2']);
  h.calls[0].ack();
  assert.strictEqual(h.calls[1].m, 'new');
});

test('nack retries with exponential backoff, then drops and reports', function () {
  var h = harness();
  var failed = 0;
  h.q.enqueue('a', 'A', function () { failed++; });
  h.q.enqueue('b', 'B');
  var delays = [];
  for (var i = 0; i < 5; i++) {
    var before = h.clock.now();
    h.calls[h.calls.length - 1].nack({});
    if (i < 4) {
      var n = h.calls.length;
      h.clock.advance(10000);
      assert.strictEqual(h.calls.length, n + 1, 'retried');
      assert.strictEqual(h.calls[h.calls.length - 1].m, 'A');
      delays.push(before);
    }
  }
  assert.strictEqual(failed, 1);
  assert.strictEqual(h.calls[h.calls.length - 1].m, 'B', 'moves on after giving up');
});

test('backoff delays are 400, 800, 1600, 3200 ms', function () {
  var h = harness();
  h.q.enqueue('a', 'A');
  [400, 800, 1600, 3200].forEach(function (d) {
    var n = h.calls.length;
    h.calls[n - 1].nack({});
    h.clock.advance(d - 1);
    assert.strictEqual(h.calls.length, n, 'not yet at ' + (d - 1));
    h.clock.advance(1);
    assert.strictEqual(h.calls.length, n + 1, 'retried at ' + d);
  });
});

test('a newer item with the same id wins over retrying the old one', function () {
  var h = harness();
  h.q.enqueue('row:0', 'old');
  h.q.enqueue('row:0', 'new');   // queued behind the in-flight old
  h.calls[0].nack({});
  h.clock.advance(400);
  assert.strictEqual(h.calls[1].m, 'new');
  assert.strictEqual(h.q.size(), 1);
});

test('drop removes queued items by id', function () {
  var h = harness();
  h.q.enqueue('a', 1);
  h.q.enqueue('row:5', 1);
  h.q.enqueue('row:1', 1);
  h.q.drop(function (id) { return id === 'row:5'; });
  assert.deepStrictEqual(h.q.ids(), ['row:1']);
});
