// AppMessage queue: one message in flight, retry with exponential backoff on
// NACK, and coalescing by id so a newer row/status replaces a queued older one.

'use strict';

var MAX_RETRIES = 4;
var BASE_DELAY_MS = 400;

function createQueue(send, log, schedule) {
  var pending = [];        // { id, message, onFail }
  var inFlight = null;     // the item being sent
  var attempts = 0;
  var waiting = false;     // a retry is scheduled
  schedule = schedule || setTimeout;

  function describe(error) {
    try {
      return error && error.error && error.error.message ? error.error.message : JSON.stringify(error);
    } catch (e) {
      return String(error);
    }
  }

  function pump() {
    if (inFlight || waiting || pending.length === 0) return;
    var item = pending.shift();
    inFlight = item;
    send(item.message, function onAck() {
      if (inFlight !== item) return;
      inFlight = null;
      attempts = 0;
      pump();
    }, function onNack(error) {
      if (inFlight !== item) return;
      inFlight = null;
      attempts++;
      if (attempts > MAX_RETRIES) {
        log('dropping ' + item.id + ' after ' + MAX_RETRIES + ' retries: ' + describe(error));
        attempts = 0;
        if (item.onFail) item.onFail();
        pump();
        return;
      }
      // Retry the same item first, unless a newer one with its id was queued meanwhile.
      var newer = pending.some(function (p) { return p.id === item.id; });
      if (!newer) pending.unshift(item);
      var delay = BASE_DELAY_MS * Math.pow(2, attempts - 1);
      log('send failed (' + describe(error) + '), retry ' + attempts + ' in ' + delay + 'ms');
      waiting = true;
      schedule(function () { waiting = false; pump(); }, delay);
    });
  }

  /** Queue `message` under `id`; a queued (not in-flight) item with the same id is replaced in place. */
  function enqueue(id, message, onFail) {
    var item = { id: id, message: message, onFail: onFail || null };
    for (var i = 0; i < pending.length; i++) {
      if (pending[i].id === id) {
        pending[i] = item;
        pump();
        return;
      }
    }
    pending.push(item);
    pump();
  }

  /** Remove queued (not in-flight) items whose id matches `predicate`. */
  function drop(predicate) {
    pending = pending.filter(function (p) { return !predicate(p.id); });
  }

  return {
    enqueue: enqueue,
    drop: drop,
    size: function () { return pending.length + (inFlight ? 1 : 0); },
    ids: function () { return pending.map(function (p) { return p.id; }); }
  };
}

module.exports = { createQueue: createQueue, MAX_RETRIES: MAX_RETRIES, BASE_DELAY_MS: BASE_DELAY_MS };
