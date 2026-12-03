// Plugin action runner with optimistic overrides.
//
// - One call in flight per target (key); a newer request for the same target
//   waits and replaces any older waiting one (latest wins).
// - While a call is pending, the target shows the requested state (override).
// - On success the override stays until fresh source data has had a chance to
//   arrive (SETTLE_MS), then the plugin's own data rules again.
// - On failure or timeout the override is dropped (rollback) and onFailed is
//   called with a short message. A late reply after a timeout is ignored.

'use strict';

var L = require('./lights');

var TIMEOUT_MS = 15000;
var SETTLE_MS = 1500;      // data newer than this after success replaces the override
var SETTLED_MAX_MS = 10000; // a settled override never outlives this

function createActions(opts) {
  var invoke = opts.invoke;           // (call) -> Promise<result>
  var schedule = opts.schedule || setTimeout;
  var cancel = opts.cancel || clearTimeout;
  var now = opts.now || Date.now;
  var onChange = opts.onChange || function () {};   // (key) override changed
  var onFailed = opts.onFailed || function () {};   // (key, text, code)
  var log = opts.log || function () {};
  var timeoutMs = opts.timeoutMs || TIMEOUT_MS;

  var overrides = {};   // key -> { value: {on?|bri?}, state: 'pending'|'settled', at }
  var inFlight = {};    // key -> token
  var waiting = {};     // key -> { entry, op, value }
  var nextToken = 1;

  function request(entry, op, value) {
    var key = entry.key;
    overrides[key] = { value: L.overrideFor(op, value), state: 'pending', at: now() };
    onChange(key);
    if (inFlight[key]) {
      waiting[key] = { entry: entry, op: op, value: value };
      return;
    }
    start(entry, op, value);
  }

  function start(entry, op, value) {
    var key = entry.key;
    var token = nextToken++;
    inFlight[key] = token;
    var call = L.actionCall(entry, op, value);
    var timer = schedule(function () {
      if (inFlight[key] !== token) return;
      log(call.action + ' timed out');
      finish(key, token, { ok: false, code: 'TIMEOUT' });
    }, timeoutMs);

    var promise;
    try {
      promise = invoke(call, timeoutMs);
    } catch (e) {
      promise = null;
    }
    if (!promise || typeof promise.then !== 'function') {
      cancel(timer);
      finish(key, token, { ok: false, code: 'UNKNOWN' });
      return;
    }
    promise.then(function (result) {
      cancel(timer);
      finish(key, token, result && typeof result === 'object' ? result : { ok: false, code: 'UNKNOWN' });
    }, function () {
      cancel(timer);
      finish(key, token, { ok: false, code: 'UNKNOWN' });
    });
  }

  function finish(key, token, result) {
    if (inFlight[key] !== token) return;   // timed out earlier, or superseded
    delete inFlight[key];
    var next = waiting[key];
    delete waiting[key];
    if (result.ok === true) {
      if (!next && overrides[key]) {
        overrides[key].state = 'settled';
        overrides[key].at = now();
        onChange(key);
      }
    } else {
      var code = typeof result.code === 'string' ? result.code : 'UNKNOWN';
      log('action failed: ' + code);
      if (!next) {
        delete overrides[key];
        onChange(key);
      }
      onFailed(key, L.actionErrorText(code), code);
    }
    if (next) start(next.entry, next.op, next.value);
  }

  /** Fresh source data arrived: drop settled overrides that it can now speak for. */
  function dataArrived() {
    var t = now();
    Object.keys(overrides).forEach(function (key) {
      var o = overrides[key];
      if (o.state === 'settled' && t - o.at >= SETTLE_MS) {
        delete overrides[key];
      }
    });
  }

  function overrideOf(key) {
    var o = overrides[key];
    if (!o) return null;
    if (o.state === 'settled' && now() - o.at > SETTLED_MAX_MS) {
      delete overrides[key];
      return null;
    }
    return o.value;
  }

  function busy(key) { return !!inFlight[key]; }

  return { request: request, dataArrived: dataArrived, overrideOf: overrideOf, busy: busy };
}

module.exports = { createActions: createActions, TIMEOUT_MS: TIMEOUT_MS, SETTLE_MS: SETTLE_MS, SETTLED_MAX_MS: SETTLED_MAX_MS };
