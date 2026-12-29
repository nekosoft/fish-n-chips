# Developing

How to find your way around the code and extend it. For how the pieces fit
together, read [Architecture](architecture.md) first; this page is the
practical side.

## Finding things

| If you want to change… | Look in |
|---|---|
| What a device is recognised as | `signatures/*.json`, then `tools/sigs/compile.py` |
| How matching works (rule kinds, priority) | `components/classifier/classifier.c` |
| Following / BLE spam / Evil twin / Deauth | `components/behaviour/behaviour.c`, constants in `behaviour.h` (the deauth thresholds and the channel hopping are `BEH_DEAUTH_*`) |
| What counts as an alert, the cat's or fish's mood | `assess()` in `components/ui/ui.c` |
| A screen's layout or controls | `components/ui/ui.c`: one `*_tick` and `*_input` pair per screen |
| The home-screen characters | `cat_scene()` and `fish_scene()` in `components/ui/ui.c` |
| Sprites and icons | `art/*.json`, drawn with `tools/art/editor.py` |
| A setting | `components/settings/`, plus its row in `set_tick()` / `set_input()` in `ui.c` |
| Decoding drone Remote ID messages | `components/remoteid/` (pure, host-tested) |
| Parsing captured Wi-Fi frames | `components/wifi_frames/` (pure, host-tested); capture itself is in `components/wifi_scan/` |
| How often the radios scan | `components/scanner/scanner.h` |
| Pins, screen size, a new board | `components/board/board.h`, `components/display/`, `components/input/` |
| Boot order | `src/main.c` |

`ui.c` is the largest file (about 1,900 lines) and reads top to bottom:
status bar and navigation rail, shared formatting, `assess()`, HOME, the
ALERT / SNIFF lists, the detail screen, SETTINGS, then the screen registry
and the task loop.

Files named `*.gen.c` / `*.gen.h` are generated. Don't edit them; edit the
JSON and run the compiler.

## The loop

```sh
pio run -e tdisplay_s3 -t upload     # build and flash the S3
pio device monitor -e tdisplay_s3    # watch the log (115200)
tests/host/run.sh                    # classifier + behaviour tests, no board needed
pre-commit run --all-files           # formatting and static checks, as CI runs them
```

The log prints a line for every classified device
(`classified Tile @ RSSI -61 …`) and every screen change, which is usually
enough to see what the firmware thinks is happening.

Code style is enforced by `clang-format` (LLVM base, 4 spaces, 120
columns) through pre-commit. Commit messages follow the pattern already in
the history: `feat(ui): …`, `fix(sigs): …`, `docs: …`.

## Recipes

### Add a signature

1. Create `signatures/<category>.json`. Start from a similar one; the
   fields are in the [signature schema](signatures/schema.md). Write an
   `about` sentence for the detail screen, and list your sources and
   caveats in `sources` and `notes`.
2. Pick an existing `icon`, or add `art/icon_<name>.json` (8×8) first.
3. Add at least one case to `tests/host/test_classifier.c`: a hand-built
   advert or SSID and the category and confidence you expect. Add a
   negative case if the rule is broad.
4. Run `tests/host/run.sh` (it recompiles the signatures), then build.

Choosing severity: `info` appears in SNIFF only. `warn` is a medium alert
(amber bell, the character curious): ordinary things that might record
you, like home cameras. `alert` is a high alert (red bell, the character
alarmed): surveillance and police kit, camera glasses, drones. Set `"tracker": true` only for
things that can be planted on a person, because the Following detector
watches those. If a specific rule must beat a broad one, give it a higher
`priority`.

### Add or change art

Run `python3 tools/art/editor.py`, open http://127.0.0.1:8030, draw, save.
Saving regenerates `art.gen.{h,c}`. A sprite named `foo` becomes
`foo_anim` (and `foo_sprite` if it has one frame) plus `FOO_W`, `FOO_H`.
New colours go in `EXTRA_COLORS` in `tools/art/compile.py`. See the
[sprite schema](art-schema.md).

### Add a home-screen character

The fish is the worked example.

1. Draw the sprite (above). Draw it facing right; use
   `display_blit_sprite_flip()` to face it left.
2. Add a value to `character_t` and a name to `SETTINGS_CHARACTER_NAMES`
   in `components/settings/`. The settings row cycles through them.
3. Write `<name>_scene(int y0, int bottom)` in `ui.c`: draw the background,
   move the character, draw it, then call `draw_heart()` and
   `draw_mood_mark()`. Read `s_seen.mood` for calm / curious / alarmed and
   `s_home.tick` for time.
4. Call it from `home_tick()`.

Keep movement in whole sprite pixels (multiples of the draw scale) so the
character stays on the pixel grid, and compute positions from `DISPLAY_W`
and the area you are given so it works on both boards.

### Add a setting

1. Add the field to `settings_t`, a default in `settings_init()`, load it
   from NVS there, and add a setter that saves it (`save_u8` /
   `save_bool`).
2. Add a row: a value in the `SET_*` enum, a line in `set_tick()`, a case
   in `set_input()`.
3. Check the rows still fit on the v1.1 (109 px of content height).

### Add a screen

1. Add an id to `screen_id_t` and an entry in `s_screens[]` with
   `on_enter`, `on_tick` and `on_input`.
2. In `on_tick`: draw the content, then `draw_status()`, `draw_bar()` and
   `display_flush()`.
3. To reach it from the rail, draw a 10×10 `art/nav_<name>.json` icon, add
   it to `s_bar_icons` / `s_bar_target` and bump `BAR_N`. A fourth icon
   still fits at 3× on the S3 (42 px per item).

### Add a behaviour detector

`behaviour.c` is pure logic: every entry point takes `now_ms`, so it runs
on a laptop. Add a `beh_alert_kind_t`, feed it from `ble_scan.c` or
`wifi_scan.c`, report it from `behaviour_alerts()`, and add cases with
simulated time to `tests/host/test_behaviour.c`. Give it text in
`fmt_alert()` in `ui.c`.

### Add a board

One IDF target is one board today. A new board on a new target needs a
section in `board.h`, a PlatformIO env, an `sdkconfig.defaults.<target>`
overlay, and, if the panel bus is new, a `display_panel_*.c` backend
selected in `components/display/CMakeLists.txt`. A second board on an
existing target would need the board selection reworked first.

### See the DRONE page without a drone

A build flag feeds the scanner a made-up drone (serial
`DEMO-NOT-REAL-DRONE`, flying near 0° N, 0° E). Nothing is transmitted.

```sh
PLATFORMIO_BUILD_FLAGS="-DFNC_DEMO_DRONE" pio run -e tdisplay_s3 -t upload
```

Open "Drone RID" in SNIFF or ALERT and page to DRONE. Flash a normal build
(`pio run -e tdisplay_s3 -t upload`) afterwards: a demo build always shows
a drone that is not there.

### See the lantern, the bell and the fish react

`-DFNC_DEMO_LANTERN` steps the alert level every 20 s: quiet, medium,
high, and round again (logged as `DEMO lantern: …`). Only the bell, the
character's mood and the lantern follow it; the ALERT list stays as it is.
Use the fish character to see the lantern.

```sh
PLATFORMIO_BUILD_FLAGS="-DFNC_DEMO_LANTERN" pio run -e tdisplay_s3 -t upload
```

### See every surveillance card without the real thing

Another build flag starts the board in surveillance mode and plays one
catch of each kind: a medium and a high camera, glasses, body cam, Flock,
drone, Flipper, skimmer, a tracker following you, BLE spam, an evil twin,
two catches at once (the "#n +1" queue) and a nibble. The next one comes
5 s after the last card is put away or times out; each is logged as
`DEMO n/13`. Nothing is transmitted.

```sh
PLATFORMIO_BUILD_FLAGS="-DFNC_DEMO_CATCHES" pio run -e tdisplay_s3 -t upload
```

The cards to check are in the [device checklist](https://github.com/nekosoft/fish-n-chips/blob/main/tests/device-checklist.md)
(D1–D14). Flash a normal build afterwards; it comes back in surveillance
mode, because the demo turned it on, so hold bottom to reel in.

## Good places to help

These are open, in rough order of how self-contained they are. Details are
in the [roadmap](roadmap.md).

- **Field-test the catalogue.** Carry it somewhere busy, compare ALERT with
  SNIFF, and note misses and false positives per signature. Only three
  signatures have been seen against real devices.
- **Check the T-Display v1.1.** It builds but has not been run since the
  two-board split.
- **Art.** More characters, mood-specific animations for the fish, icons.
- **Signatures that need captures.** Axon Signal, micromobility adverts,
  Motorola VB400: these need over-the-air recordings rather than documents.
- **Masked rules.** A `manuf_data_mask` rule kind would let the classifier
  tell an AirTag from other Find My devices.
- **Sighting log** and **Wi-Fi Remote ID**: the two larger pieces left on
  the roadmap.

## Before opening a pull request

- `tests/host/run.sh` passes, and you added cases for what you changed.
- The parts of `tests/device-checklist.md` your change touches pass on a board.
- `pio run` builds both environments.
- `pre-commit run --all-files` is clean.
- README, `CHANGELOG.md` and these pages describe the new behaviour.
