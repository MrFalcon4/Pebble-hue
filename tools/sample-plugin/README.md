# SAMPLE Hue fixture (emulator only)

A plugin-only pbw with made-up lights kept in memory, shaped like the Pebble
Hue plugin's `home/home_lights`, `home/room_lights`, `home/light` sources and
its `set_on` / `set_brightness` actions. It talks to no bridge and makes no
network requests. Every name says "(sample)", and "Porch (fails)" refuses
every action so the watch's rollback can be seen.

Only a Hue Lights build made with `HUE_LIGHTS_SAMPLE=1` talks to it (uuid
`290994a5-…a96b`), and the watch then shows a **SAMPLE** badge. The release
build pins the real Hue plugin uuid and contains no reference to this fixture.
Never publish it.

    cd tools/sample-plugin && pebble build && pebble install --emulator emery
