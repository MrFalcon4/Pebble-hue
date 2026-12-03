// EMULATOR TEST FIXTURE. Made-up lights kept in memory, shaped like the Hue
// plugin's home/* sources and set_on / set_brightness actions, so Hue Lights
// can be exercised in the SDK emulator. Talks to no bridge, no network. Every
// name says "(sample)"; Hue Lights shows a SAMPLE badge when this answers.
// "Porch (fails)" always refuses actions, to exercise the watch's rollback.

var ROOMS = [
  { id: '1', name: 'Living room (sample)', lights: ['1', '2', '3'] },
  { id: '2', name: 'Bedroom (sample)', lights: ['4', '5'] },
  { id: '3', name: 'Kitchen (sample)', lights: ['6'] },
  { id: '4', name: 'Outside (sample)', lights: ['7'] }
];
var LIGHTS = {
  '1': { name: 'Floor lamp (sample)', on: true, bri: 70, reachable: true },
  '2': { name: 'Ceiling (sample)', on: true, bri: 40, reachable: true },
  '3': { name: 'TV strip (sample)', on: false, bri: 0, reachable: true },
  '4': { name: 'Bedside (sample)', on: false, bri: 0, reachable: true },
  '5': { name: 'Wardrobe (sample)', on: false, bri: 0, reachable: false },
  '6': { name: 'Pendants (sample)', on: true, bri: 100, reachable: true },
  '7': { name: 'Porch (fails)', on: false, bri: 0, reachable: true }
};
var LIGHT_ORDER = ['1', '2', '3', '4', '5', '6', '7'];
var FAILING_LIGHT = '7';
var SOURCES = ['home/light', 'home/room_lights', 'home/home_lights'];

function props(name, on, percent, reachable) {
  var reading = !reachable ? '--' : (!on ? 'Off' : percent + '%');
  return {
    name: { shortText: { text: name } },
    on: { boolean: { value: !!on }, shortText: { text: reachable ? (on ? 'On' : 'Off') : '--' } },
    brightness: { numericValue: { value: on ? percent : 0, unit: '%', min: 0, max: 100 }, shortText: { text: reading } }
  };
}

function average(ids) {
  var lit = ids.filter(function (id) { return LIGHTS[id].on; });
  if (!lit.length) return { on: false, bri: 0 };
  var sum = lit.reduce(function (s, id) { return s + LIGHTS[id].bri; }, 0);
  return { on: true, bri: Math.round(sum / lit.length) };
}

function instances(item) {
  if (item === 'light') {
    return LIGHT_ORDER.map(function (id) {
      var l = LIGHTS[id];
      return { instanceId: id, properties: props(l.name, l.on, l.bri, l.reachable) };
    });
  }
  if (item === 'room_lights') {
    return ROOMS.map(function (r) {
      var a = average(r.lights);
      return { instanceId: r.id, properties: props(r.name, a.on, a.bri, true) };
    });
  }
  var all = average(LIGHT_ORDER);
  return [{ instanceId: '0', properties: props('Home (sample)', all.on, all.bri, true) }];
}

Pebble.registerSourceHandler(function (request, respond) {
  if (request.item !== 'light' && request.item !== 'room_lights' && request.item !== 'home_lights') {
    respond.error('PLUGIN_UNAVAILABLE', 'unknown item ' + request.item);
    return;
  }
  respond.data({ validUntilMs: Date.now() + 30 * 1000, instances: instances(request.item) });
});

function targets(item, id) {
  if (item === 'light') return LIGHTS[id] ? [id] : null;
  if (item === 'room_lights') {
    var room = ROOMS.filter(function (r) { return r.id === id; })[0];
    return room ? room.lights : null;
  }
  if (item === 'home_lights') return LIGHT_ORDER;
  return null;
}

Pebble.registerActionHandler(function (request, respond) {
  var args = request.args || {};
  var ids = targets(args.item, String(args.instanceId));
  if (!ids) {
    respond.error('INVALID_ARGS', 'unknown ' + args.item + ' ' + args.instanceId);
    return;
  }
  if (args.item === 'light' && args.instanceId === FAILING_LIGHT) {
    respond.error('PLUGIN_UNAVAILABLE', 'sample failure (by design)');
    return;
  }
  var text;
  if (request.action === 'set_on') {
    ids.forEach(function (id) {
      var l = LIGHTS[id];
      if (!l.reachable) return;
      l.on = !!args.on;
      if (l.on && l.bri === 0) l.bri = 100;
    });
    text = args.on ? 'Turned on.' : 'Turned off.';
  } else if (request.action === 'set_brightness') {
    var p = Math.max(0, Math.min(100, Math.round(Number(args.percent) || 0)));
    ids.forEach(function (id) {
      var l = LIGHTS[id];
      if (!l.reachable) return;
      if (p === 0) { l.on = false; } else { l.on = true; l.bri = p; }
    });
    text = p === 0 ? 'Turned off.' : 'Set to ' + p + '%.';
  } else {
    respond.error('PLUGIN_UNAVAILABLE', 'unknown action ' + request.action);
    return;
  }
  // Pretend a bridge round trip, so the watch's optimistic state is visible.
  setTimeout(function () { respond.ok({ text: text, refreshed: SOURCES }); }, 400);
});
