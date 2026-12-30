# Hue Lights for Pebble Time 2

A watchapp that controls Philips Hue lights through the Pebble team's **Hue plugin** (phone-side plugin in the
Pebble app 2.0+). It shows your home, rooms and lights, switches them on/off, and sets brightness. No color,
no scenes. Emery (Pebble Time 2) only, manifest v2.

The app never talks to a Hue bridge. PKJS subscribes to the plugin's `home/home_lights`, `home/room_lights`
and `home/light` sources and calls its `set_on` / `set_brightness` actions. The plugin owns pairing and the
bridge connection.

## Use

1. In the Pebble app, install the Hue plugin, press the bridge button, tap **Pair** in the plugin settings.
2. Install `pebble-hue.pbw`; accept the HomeControl / InvokeAction permission prompt for the Hue plugin.
3. List: UP/DOWN move, SELECT opens a light, long SELECT toggles it. Detail: Power switch and Brightness.
   Brightness: UP/DOWN in 10% steps (0% = off), sent 700 ms after the last press, or at once on SELECT/BACK.
   Touch: drag to change, tap to send and close, swipe right to go back.
4. Header badges: `STALE 5m` (no phone update for 150 s), `NO PHONE` (watch lost the phone). Setup states
   (plugin missing, not paired, permission, bridge unreachable) have their own screens or toasts.

## Build

    pebble clean && pebble build        # release: pins only the Hue plugin uuid
    npm test                            # JS tests + host C tests (ASan/UBSan)
    npm run check-release               # fails if the fixture uuid or sample text is in the release JS

Emulator build (labeled SAMPLE, talks to a fixture plugin, never for release):

    (cd tools/sample-plugin && pebble build)
    HUE_LIGHTS_SAMPLE=1 pebble build
    pebble install --emulator emery tools/sample-plugin/build/sample-plugin.pbw
    pebble install --emulator emery build/app.pbw

Always `pebble clean` before a release build after a sample build.

## Layout

- `src/pkjs/` phone side: `lights.js` (validation, pure), `queue.js` (one in flight, coalesce, backoff),
  `actions.js` (one call per target, latest wins, timeout, optimistic overrides), `app.js` (wiring),
  `index.js`.
- `src/c/` watch side: `model` (rows, persist, change masks), `comm` (AppMessage, retries, confirm timeout,
  connection), `list/detail/level_window`, `toast`, `ui`, `perf`, `text_util`, `level_logic`.
- `test/` JS tests (56) and `test/c/` host C tests (`sh test/c/run.sh`).
- `tools/sample-plugin/` emulator-only fixture plugin; `docs/screens/` emulator screenshots; `docs/logs/`.

## Design notes

- Speed: cold launch paints persisted rows in ~5-16 ms; actions are optimistic; the phone sends only changed
  rows; nothing runs per frame (the only timers are the minute tick and short-lived retry/debounce/confirm
  timers).
- Reliability: send retries (3 tries, 300/600 ms), 20 s confirm timeout, rollback with toast + vibration,
  distinct states for missing plugin / not paired / no permission / bridge unreachable / no phone, resync
  (`hello`) on reconnect or PKJS restart, snapshot validated all-or-nothing, all inbound tuples type- and
  range-checked.
- Release builds contain an inert SAMPLE badge code path (never triggered: the release PKJS has no fixture uuid).
  A snapshot saved by a sample build would show SAMPLE until the first real update; clean installs are fine.
