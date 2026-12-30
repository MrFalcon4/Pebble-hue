# Hue Lights: control Philips Hue from the Pebble Time 2 via the Pebble Hue plugin

Branch `feat/hue-lights`, local commits only (not pushed). Emery only, manifest v2, uuid
`36a0a708-a590-4c89-9875-98cfa9a074e6`. Original code; nothing copied from coredevices repos.

## What it does
Home / Rooms / Lights list, detail card (Power, Brightness), full-screen brightness (10% steps, 700 ms
debounce, touch drag), long SELECT toggles. PKJS pins plugin `6f9c1a44-3d1e-4b8a-9c2f-0d5e7a1b3c40`,
subscribes to `home/home_lights`, `home/room_lights`, `home/light`, and calls `set_on` / `set_brightness`.
Declares HomeControl + InvokeAction for that plugin. No color, no scenes.

## Fast
- Cold launch paints the persisted snapshot at +5..16 ms after `main()` (7 emulator launches: 7, 7, 6, 6, 6, 5,
  16 ms; first row drawn).
- Optimistic UI; one action in flight per target, latest value wins; diff-only row sends; 250 ms flush
  coalescing; 700 ms brightness debounce.
- Change masks: the menu reloads only when rows are added/removed, repaints only on visible changes. Phone
  resending 12 identical rows: 12 skipped, 0 repaints. No per-frame timers. (Pebble repaints a whole window
  when any layer is dirty, so per-row repaint is not possible with MenuLayer.)
- Release size: text 16,339 B, data 152 B, bss 3,632 B. Heap after init 1,336 B used; peak 1,452 to 2,964 B
  across runs. Stack use not measured.

## Reliable
- Watch send: outbox busy/failed retried 3 times (300, 600 ms), then rollback + toast + vibration. Queue of 4
  (latest per light+op); overflow rolls back the oldest visibly. 20 s watch-side confirm timeout
  ("No answer from phone"). Refused at once while the phone is disconnected.
- Phone side: queue with ack/nack and 400*2^n backoff, 15 s action timeout, late replies ignored, rollback row
  + toast on failure.
- Distinct, recoverable states without relaunch: plugin missing, not paired (AUTH_REQUIRED), no permission,
  bridge unreachable (PLUGIN_UNAVAILABLE; rows kept, STALE after 150 s), no phone (`NO PHONE`), empty home.
- Resync: `hello` on watch start, reconnect, or dropped inbox; PKJS `ready` resubscribes.
- Inbound validation on both sides; persisted snapshot versioned, throttled to one write per 5 min,
  all-or-nothing load; freshness is persisted (bug found in emulator logs and fixed).

## Verification (commands run, results)
| Command | Result |
|---|---|
| `npm test` | 56/56 JS tests pass; host C suites pass (level logic; text cleaner, 300,000 fuzz cases; model + persist, 20,000 corruption cases; comm, 10 scenarios on a virtual clock), all with `-Werror` + ASan/UBSan |
| `pebble clean && pebble build` | zero compiler warnings; one SDK linker notice ("LOAD segment with RWX permissions", also in the stocks build) |
| `npm run check-release` | OK: pins the Hue uuid; no fixture uuid or sample text in release JS |
| `HUE_LIGHTS_SAMPLE=1 pebble build` + fixture plugin | emulator runs below |

## Scenario table
| Scenario | Emulator | Unit-only | Needs real watch/phone |
|---|---|---|---|
| Cold launch from snapshot, timing | yes | model tests (persist) | real flash latency |
| Cold launch with phone already disconnected (NO PHONE badge, rows shown) | yes | | |
| List / sections / SAMPLE badge / unreachable row strike | yes | | |
| Toggle on/off from list | yes (fixture) | | real bulbs |
| Detail card, brightness screen, "Off" at 0% | yes | level logic | |
| 700 ms debounce (5 presses -> 1 send, 699 ms measured on host) | yes | level logic, JS | |
| invokeAction path + failure rollback + toast ("Porch (fails)") | yes (fixture returns PLUGIN_UNAVAILABLE) | actions/app tests | real plugin errors |
| Optimistic state while phone side frozen | yes (screenshot 11) | | |
| STALE badge and recovery | yes (`kill -STOP` pypkjs, 5 min) | | |
| Phone disconnect: badge, refused action toast | yes | comm test (queue rollback, hello on reconnect) | real BT drops |
| Setup screen, plugin not installed | yes (earlier build) | app tests | |
| Not paired (AUTH_REQUIRED), bridge unreachable, no permission | | app + fuzz tests | real plugin |
| Watch send retry (busy/fail) + give up + rollback | | comm host test (virtual clock) | real AppMessage failures |
| 20 s confirm timeout, latest-wins, queue overflow | | comm host test | |
| Malformed rows / persist corruption / garbage plugin data / 10k lists | | fuzz tests (JS, text, model, comm) | |
| PKJS restart resubscribes | | app test | real phone kills PKJS |
| Timeline quick view (unobstructed area) | attempted, not verified: `emu-set-timeline-quick-view on` rendered no obstruction | | yes |
| Touch drag / tap / swipe | | level logic only | yes |
| Plugin pairing, permission prompt, real latency, vibration | | | yes |

## Limits and notes
- Watch send retry / confirm timeout is covered by a **host test with a fake AppMessage, timers and
  connection service**, not by the emulator (the emulator cannot fail AppMessage on demand).
- Emulator `time_ms()` seconds/ms can disagree by ~1 s; the debounce number comes from host-side timestamps of
  the log stream (log relay latency not measured).
- Emulator quirks: `emu-bt-connection --connected no` takes about 20-30 s to reach the app; screenshots can
  lag UI changes by several seconds; `pebble logs`/screenshots/buttons hang while pypkjs is stopped.
- Release contains an inert SAMPLE badge code path (see README). Always `pebble clean` after a sample build.
- Not tested: real Hue plugin or bridge (nothing was sent to either), real watch, stack high-water mark.
