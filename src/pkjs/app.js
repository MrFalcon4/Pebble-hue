// Hue Lights, phone side. Reads the Hue plugin's home/* sources (pinned to the
// plugin's uuid), forwards validated rows to the watch, and turns watch
// actions into Pebble.invokeAction calls on the same plugin.
//
// Everything Pebble-specific is injected (env.Pebble, timers, clock), so the
// whole flow runs under Node in test/app.test.js.

'use strict';

var L = require('./lights');
var createQueue = require('./queue').createQueue;
var createActions = require('./actions').createActions;

var HEARTBEAT_MIN_MS = 50 * 1000;    // "still fresh" note when nothing changed
var FIRST_DATA_TIMEOUT_MS = 30 * 1000;
var FLUSH_DELAY_MS = 250;            // coalesce the three sources into one pass
var FIRST_FLUSH_WAIT_MS = 2000;      // at start, wait this long for all three

function createApp(env) {
  var P = env.Pebble;
  var target = env.target;           // { pluginUuid, sampleUuid|null }
  var schedule = env.schedule || setTimeout;
  var cancel = env.cancel || clearTimeout;
  var now = env.now || Date.now;
  var log = env.log || function () {};

  var queue = createQueue(function (message, ack, nack) {
    P.sendAppMessage(message, ack, nack);
  }, log, schedule);

  var byKind = [[], [], []];
  var haveData = [false, false, false];
  var errors = [null, null, null];   // last error code per kind, cleared by data
  var firstDataAt = 0;
  var lastDataAt = 0;
  var lastBeatAt = 0;
  var sample = false;
  var status = L.STATUS.LOADING;
  var sentStatus = null;
  var sentRows = [];
  var lastTotal = -1;
  var rows = [];                     // current combined rows (with overrides)
  var flushTimer = null;
  var firstDataTimer = null;
  var started = false;
  var subscriptions = [];
  var toastSeq = 0;

  var actions = createActions({
    invoke: function (call, timeoutMs) {
      return P.invokeAction({ plugin: target.pluginUuid, action: call.action, args: call.args, timeoutMs: timeoutMs });
    },
    schedule: schedule,
    cancel: cancel,
    now: now,
    log: log,
    onChange: function (key) { invalidateKey(key); scheduleFlush(0); },
    onFailed: function (key, text) { toast(text); }
  });

  function toast(text) {
    queue.enqueue('toast:' + (toastSeq++), L.toastMessage(text));
  }

  function invalidateKey(key) {
    for (var i = 0; i < rows.length; i++) {
      if (rows[i].key === key) sentRows[i] = null;
    }
  }

  function setStatus(next, force) {
    status = next;
    if (!force && sentStatus === next) return;
    sentStatus = next;
    queue.enqueue('status', L.statusMessage(next, sample));
  }

  function pluginInstalled() {
    if (typeof P.enumeratePlugins !== 'function') return null;
    try {
      var list = P.enumeratePlugins();
      if (!Array.isArray(list)) return null;
      return list.some(function (p) { return p && p.uuid === target.pluginUuid; });
    } catch (e) {
      return null;
    }
  }

  var flushAt = 0;
  function scheduleFlush(delay) {
    var at = now() + delay;
    if (flushTimer) {
      if (flushAt <= at) return;     // already due sooner
      cancel(flushTimer);
    }
    flushAt = at;
    flushTimer = schedule(function () { flushTimer = null; flush(false); }, delay);
  }

  function allKindsIn() { return haveData[0] && haveData[1] && haveData[2]; }

  function flush(force) {
    var combined = L.combine(byKind);
    rows = combined.map(function (e) { return L.withOverride(e, actions.overrideOf(e.key)); });
    var total = rows.length;

    if (total === 0) {
      if (allKindsIn()) setStatus(L.STATUS.EMPTY, force);
      lastTotal = 0;
      sentRows = [];
      queue.drop(function (id) { return id.indexOf('row:') === 0; });
      return;
    }
    if (status !== L.STATUS.OK) setStatus(L.STATUS.OK, force);
    if (force || total !== lastTotal) {
      sentRows = [];
      queue.drop(function (id) { return id.indexOf('row:') === 0 && Number(id.slice(4)) >= total; });
    }
    lastTotal = total;

    var sent = 0;
    rows.forEach(function (entry, i) {
      var msg = L.rowMessage(entry, i, total);
      var fp = JSON.stringify(msg);
      if (sentRows[i] === fp) return;
      sentRows[i] = fp;
      sent++;
      queue.enqueue('row:' + i, msg, function () { if (sentRows[i] === fp) sentRows[i] = null; });
    });
    if (sent > 0 || force || now() - lastBeatAt >= HEARTBEAT_MIN_MS) beat();
  }

  function beat() {
    lastBeatAt = now();
    queue.enqueue('beat', L.beatMessage((now() - lastDataAt) / 1000, sample));
  }

  function onData(kind, envelope) {
    if (firstDataTimer) { cancel(firstDataTimer); firstDataTimer = null; }
    var t = now();
    if (!firstDataAt) firstDataAt = t;
    lastDataAt = t;
    sample = !!(target.sampleUuid && envelope && envelope.pluginUuid === target.sampleUuid);
    byKind[kind] = L.entriesFromEnvelope(kind, envelope);
    haveData[kind] = true;
    errors[kind] = null;
    actions.dataArrived();
    if (allKindsIn() || t - firstDataAt >= FIRST_FLUSH_WAIT_MS) {
      scheduleFlush(FLUSH_DELAY_MS);
    } else {
      scheduleFlush(FIRST_FLUSH_WAIT_MS);
    }
  }

  function onError(kind, err) {
    var code = err && typeof err.code === 'string' ? err.code : 'UNKNOWN';
    log(L.ITEM_OF_KIND[kind] + ' error: ' + code);
    errors[kind] = code;
    var next = L.statusForError(code, pluginInstalled());
    // Setup problems hide the list; a temporary bridge problem keeps the last
    // rows on the watch (it shows STALE once updates stop).
    setStatus(next, false);
    if (next === L.STATUS.NOT_PAIRED || next === L.STATUS.NO_PLUGIN || next === L.STATUS.NO_PERMISSION) {
      lastTotal = -1;
      sentRows = [];
    }
  }

  function subscribe(kind) {
    var item = L.ITEM_OF_KIND[kind];
    try {
      subscriptions.push(P.subscribeToSource({
        category: 'home',
        item: item,
        properties: ['name', 'on', 'brightness'],
        limit: L.MAX_PER_KIND[kind],
        plugin: target.pluginUuid,
        onData: function (envelope) { onData(kind, envelope); },
        onError: function (err) { onError(kind, err); }
      }));
    } catch (e) {
      log('subscribe ' + item + ' failed: ' + e);
      onError(kind, { code: 'UNKNOWN' });
    }
  }

  function start() {
    if (started) return;
    started = true;
    if (typeof P.subscribeToSource !== 'function' || typeof P.invokeAction !== 'function') {
      log('this Pebble app has no plugin API');
      setStatus(L.STATUS.NO_API, true);
      return;
    }
    if (pluginInstalled() === false) {
      log('Hue plugin not installed');
      setStatus(L.STATUS.NO_PLUGIN, true);
      // Still subscribe: if it gets installed while we run, data arrives.
    }
    for (var k = 0; k < 3; k++) subscribe(k);
    firstDataTimer = schedule(function () {
      firstDataTimer = null;
      if (!firstDataAt && status === L.STATUS.LOADING) onError(0, { code: 'TIMEOUT' });
    }, FIRST_DATA_TIMEOUT_MS);
  }

  function onHello() {
    start();
    sentStatus = null;
    setStatus(status, true);
    if (status === L.STATUS.OK || rows.length > 0) flush(true);
  }

  function onAction(payload) {
    var a = L.parseAction(payload);
    if (!a) {
      log('ignoring malformed action');
      return;
    }
    var entry = null;
    var combined = L.combine(byKind);
    for (var i = 0; i < combined.length; i++) {
      if (combined[i].key === a.key) { entry = combined[i]; break; }
    }
    if (!entry) {
      toast('No longer listed');
      flush(true);
      return;
    }
    if (status === L.STATUS.NOT_PAIRED || status === L.STATUS.NO_PLUGIN || status === L.STATUS.NO_PERMISSION) {
      toast(status === L.STATUS.NO_PERMISSION ? 'Allow light control in Pebble app' : 'Pair Hue in the Pebble app');
      flush(true);
      return;
    }
    actions.request(entry, a.op, a.value);
  }

  function onAppMessage(e) {
    var p = (e && e.payload) || {};
    if (p.hello !== undefined) onHello();
    else if (p.op !== undefined) onAction(p);
  }

  return {
    start: start,
    onAppMessage: onAppMessage,
    // for tests
    _state: function () { return { status: status, rows: rows, sample: sample, queue: queue.ids() }; }
  };
}

module.exports = { createApp: createApp, HEARTBEAT_MIN_MS: HEARTBEAT_MIN_MS, FIRST_DATA_TIMEOUT_MS: FIRST_DATA_TIMEOUT_MS };
