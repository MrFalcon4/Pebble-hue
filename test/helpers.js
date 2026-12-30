'use strict';
// A manual clock + timer queue, and a fake Pebble with the plugin API.

function createClock() {
  var t = 1000000;
  var timers = [];
  var nextId = 1;
  function schedule(fn, ms) {
    var id = nextId++;
    timers.push({ id: id, at: t + (ms || 0), fn: fn });
    return id;
  }
  function cancel(id) { timers = timers.filter(function (x) { return x.id !== id; }); }
  function advance(ms) {
    var end = t + ms;
    for (;;) {
      timers.sort(function (a, b) { return a.at - b.at || a.id - b.id; });
      var next = timers[0];
      if (!next || next.at > end) break;
      timers.shift();
      t = next.at;
      next.fn();
    }
    t = end;
  }
  return { now: function () { return t; }, schedule: schedule, cancel: cancel, advance: advance, pending: function () { return timers.length; } };
}

function prop(name, on, bri, reachable) {
  return {
    name: { shortText: { text: name } },
    on: { boolean: { value: on }, shortText: { text: reachable === false ? '--' : (on ? 'On' : 'Off') } },
    brightness: { numericValue: { value: on ? bri : 0, unit: '%', min: 0, max: 100 }, shortText: { text: on ? bri + '%' : 'Off' } }
  };
}

function createPebble(opts) {
  opts = opts || {};
  var subs = {};
  var sent = [];          // messages delivered to the "watch"
  var invocations = [];   // { args, resolve, reject }
  var P = {
    subscribeToSource: function (req) {
      subs[req.item] = req;
      return { unsubscribe: function () {} };
    },
    invokeAction: function (args) {
      return new Promise(function (resolve, reject) {
        invocations.push({ args: args, resolve: resolve, reject: reject });
      });
    },
    enumeratePlugins: opts.plugins === undefined ? undefined : function () { return opts.plugins; },
    sendAppMessage: function (msg, ack, nack) {
      if (P.nackNext > 0) { P.nackNext--; nack({ error: { message: 'nack' } }); return; }
      sent.push(msg);
      ack();
    },
    nackNext: 0
  };
  return { P: P, subs: subs, sent: sent, invocations: invocations };
}

module.exports = { createClock: createClock, prop: prop, createPebble: createPebble };
