# Architecture

ESP-IDF 5.5 firmware built with PlatformIO, about 4,800 lines of C in ten
components, plus two Python code generators. One source tree builds for
both boards; the IDF target picks the board.

## The shape of it

Two radios feed two kinds of detection, and one UI task draws the result.

```mermaid
flowchart LR
    subgraph radios [Radios]
        BLE[ble_scan<br/>passive observer]
        WIFI[wifi_scan<br/>passive scan, ~10 s a sweep]
    end
    SCN[scanner<br/>background task] -->|start / restart| BLE
    SCN -->|start / restart| WIFI

    BLE -->|each advert| CLS[classifier<br/>signature match]
    WIFI -->|each access point| CLS
    BLE -->|every advert + tracker sightings| BEH[behaviour<br/>following / spam / twin]
    WIFI -->|each finished scan| BEH

    CLS -->|category + confidence<br/>stored in the device tables| UI
    BEH -->|current alerts| UI[ui<br/>HOME / SNIFF / ALERT / SET]

    SET[settings<br/>NVS] -->|ignore list| BEH
    SET --> UI
    IN[input<br/>buttons + touch] -->|event queue| UI
    UI --> DSP[display<br/>framebuffer]

    SIGS[("signatures/*.json")] -.->|"tools/sigs/compile.py"| CLS
    ART[("art/*.json")] -.->|"tools/art/compile.py"| UI
```

Detection never depends on what is on screen. Once the radios are on in
SETTINGS (they start off), the scanner task keeps both going, and the UI
only reads the results.

## Components

| Component | Lines | Job | Depends on |
|---|---|---|---|
| `board` | header | Pins, panel size and `BOARD_*` defines for each board. | — |
| `display` | 380 | Framebuffer, text, sprites, backlight. One panel backend per board: SPI (v1.1) or i80 (S3). | `board` |
| `input` | 310 | Debounced buttons and CST816S touch, delivered as one event queue. | `board` |
| `classifier` | 230 | Matches one advert or access point against the signature table. Pure logic, no I/O. | — |
| `behaviour` | 480 | Following, BLE spam, Evil twin and Deauth detectors. Pure logic; the caller passes the time. | `classifier` |
| `ble_scan` | 215 | NimBLE passive observer; table of up to 32 devices. | `classifier`, `behaviour` |
| `wifi_frames` | 100 | Parses captured 802.11 management frames: addresses, deauth reason, beacon name and security. Pure logic. | — |
| `wifi_scan` | 350 | Passive Wi-Fi scan in station mode: listens for beacons, never connects or sends; table of up to 32 access points. Promiscuous capture of management frames alongside it, and a channel hopper, when experimental deauth detection is on. | `classifier`, `behaviour`, `wifi_frames` |
| `scanner` | 50 | Background task that keeps both scans running. | `ble_scan`, `wifi_scan` |
| `settings` | 150 | Settings and the ignore list in NVS. | `behaviour`, `board` |
| `ui` | 1,370 | The four screens, the icon rail, the cat and fish, surveillance mode, screen timeout. | everything above except `scanner` |

`classifier` and `behaviour` have no hardware dependencies, which is what
lets `tests/host/run.sh` compile and test them on a laptop.

## Boot

`src/main.c` brings things up in this order:

1. NVS flash.
2. `behaviour_init()`, then `settings_init()`, which loads settings and
   pushes the ignore list into the behaviour detectors.
3. `display_init()` and `input_init()`, both given the board's fixed orientation (`BOARD_UPSIDE_DOWN`).
4. `scanner_set_radios()` with the Radios setting. With either radio on
   it starts the scanner task, which runs `wifi_scan_init()` (station
   mode, no connection) and `ble_scan_init()` (NimBLE host) for the radios
   wanted. With Radios off nothing is started.
6. `ui_start()`: splash, then the home screen.

## Tasks

| Task | Priority | Period | Does |
|---|---|---|---|
| `input` | 10 | on interrupt | Debounces the two buttons, emits press / release / long events. |
| `touch` (S3) | 9 | polling | Reads the CST816S, filters phantom touches, emits the same events with screen coordinates. |
| `ui` | 5 | 100 ms | Drains the input queue, re-assesses surroundings every 0.5 s, draws the current screen. |
| `scanner` | 4 | 500 ms | Owns the radios: initialises each the first time the Radios setting wants it, then switches it on and off (Wi-Fi by starting scans or not, Bluetooth by starting and stopping the observer; neither driver is ever shut down). Starts the BLE observer once the host is ready; starts the next Wi-Fi scan when the last is done (at most every 4 s) and restarts one stalled for 20 s. |
| NimBLE host | IDF | on advert | Runs the advert callback: table update, classify, feed behaviour. |
| Wi-Fi event loop | IDF | on scan done | Copies results, classifies each access point, feeds behaviour. |

The device tables in `ble_scan` and `wifi_scan`, and the state inside
`behaviour`, are each guarded by a mutex. The UI takes snapshots with
`ble_scan_get_results()`, `wifi_scan_get_results()` and `behaviour_alerts()`
and never touches radio state directly.

## From advert to screen

```mermaid
sequenceDiagram
    participant R as Radio (NimBLE)
    participant B as ble_scan
    participant C as classifier
    participant H as behaviour
    participant U as ui (every 0.5 s)

    R->>B: advert (address, RSSI, payload)
    B->>B: find or add in the 32-entry table
    alt not classified yet
        B->>C: classifier_ble(address, payload)
        C-->>B: category + confidence
    end
    B->>H: behaviour_ble_adv (every advert)
    B->>H: behaviour_ble_seen (if classified)
    U->>B: snapshot of the table
    U->>H: current alerts
    U->>U: assess(): mood, counts, wake screen
```

Wi-Fi follows the same path once per finished scan: each access point goes
through `classifier_wifi()`, and the whole scan goes to
`behaviour_wifi_scan()` for evil-twin detection.

Captured management frames take a shorter path. The capture callback runs
on the Wi-Fi driver's task, so it only parses the frame (`wifi_frames`)
and queues a few fields without waiting; a capture task hands deauths and
beacons to `behaviour_wifi_deauth()` / `behaviour_wifi_beacon()`, and
`behaviour_wifi_listened()` is told how long the radio spent on each
channel, so a flood is measured in frames a second actually heard there.

Every Bluetooth advert is classified, because a device's adverts change:
a tag leaves its owner, a phone alternates between advert kinds.
`classifier_should_relabel()` decides when the label follows: at once to a
higher-priority signature, otherwise only after the current one has not
matched for 30 seconds, and never back to "unrecognised". When the table is
full, the longest-unseen entry is recycled, unrecognised devices first.

A Wi-Fi scan is read in full (up to 96 access points) and all of it is
classified. The 32-entry table the UI reads is then filled with every
recognised access point first and the strongest of the rest.

## Classifier

Signatures are JSON files in `signatures/`. `tools/sigs/compile.py`
validates them and emits `components/classifier/sigs.gen.{h,c}`: an enum of
categories, a table of rules, and per-category label, icon, severity and
tracker flag. The generated files are committed.

At run time the classifier walks the table in **priority order and the
first match wins**. That ordering is what lets a specific rule ("Apple
away", a separated Find My device) beat a broad one ("Apple FM", any Find
My advert). Each match carries a **confidence** (low, medium, high), which
the UI shows as a `?` after low-confidence labels.

The classifier also reports *which* signature and alternative matched
(`sig_match_t`). The scanners store that with each device, plus the advert
behind the label, and `classifier_describe()` turns it back into text
("service data FD5A 13") for the detail screen. It only formats table
data, so the UI task can call it without touching the regex cache.

Rule kinds: `service_uuid`, `service_data_prefix`, `manuf_data_prefix`,
`name_prefix`, `name_regex`, `oui`, `ssid_prefix`, `ssid_regex`, combined
with `any_of` and `all_of`. Details in the
[signature schema](signatures/schema.md).

## Behaviour detectors

Things no single advert can tell you. All three are time-based and are
tested with simulated time.

| Alert | Trigger | Constants |
|---|---|---|
| **Following** | A tracker-category device seen for 20 minutes, in at least 4 of the 5-minute buckets, and heard in the last 2 minutes. A 10-minute gap starts it over. | `BEH_FOLLOW_*`, 24 tracked devices |
| **BLE spam** | Pairing-popup requests from 6 or more addresses first heard within 5 seconds, each at −70 dBm or stronger. Paired AirPods and Fast Pair outside pairing mode don't count. Held for 15 seconds. Each popup sender is logged once, with whether it counts. | `BEH_SPAM_*` |
| **Wi-Fi news** (information, never an alert) | A new access point for a network name whose others have been around for 5 minutes, or one address heard twice in a scan with a different channel or security. Shown in SNIFF for 10 minutes. | `BEH_AP_*`, `BEH_NEWS_*`, 192 access points remembered |
| **Evil twin** | In one Wi-Fi scan, one network name served both open and secured (strong), or by two vendors' hardware (weak). Held for 30 seconds. Only a strong twin whose name isn't ignored raises an alert (`alert_counts()` in `ui.c`); weak ones are listed in SNIFF. | `BEH_TWIN_*` |

Ignored devices are never reported as following.

## What counts as an alert

One rule in `ui.c` (`assess()`) drives the ALERT badge, the ALERT list and
the cat, so they can't disagree:

- **Serious**: any behaviour alert, plus any `warn` or `alert` match heard
  recently (Bluetooth: last 60 s; Wi-Fi: last 30 s) that isn't ignored.
- **Notable**: an `info` match of medium or high confidence.

| Cat | When |
|---|---|
| trembling, `!` | for 30 s after a *new* serious device, or while any behaviour alert is active |
| stopped, `?` | for 10 s after a *new* notable device |
| walking | otherwise |

The fish shows the same three moods as swimming, hovering with a `?`, and
darting with a `!`. Which character is drawn is the *Character* setting;
`home_tick()` calls `cat_scene()` or `fish_scene()` and the mood logic is
shared.

"New" means not among the last 64 devices the cat reacted to. A new serious
device also wakes the screen.

## UI

`ui.c` is a small screen manager: the four screens on the rail plus a
detail screen opened from a list row, each with `on_enter`, `on_tick` and
`on_input`. Every 100 ms the task clears the framebuffer,
calls the current screen's `on_tick`, and flushes. Nothing is drawn while
the backlight is off, but assessment continues.

Input is normalised before it reaches a screen: buttons and touch both
arrive as `input_event_t` (left/right, press/release/long, and for touch
the screen position). A hold of 600 ms is a long press.

## Display and art

`display` keeps a full RGB565 framebuffer (320×170 on the S3) and offers
rectangles, a 5×7 font at integer scales, and sprite and animation blits.
Layouts are computed from `DISPLAY_W` and `DISPLAY_H`, not fixed
coordinates, which is how one UI serves both panels.

Sprites are JSON in `art/`, compiled by `tools/art/compile.py` to
`components/ui/art.gen.{h,c}`. The cat, fish, heart and market stall are
referenced by symbol (the fish is a two-frame animation, mirrored with
`display_blit_sprite_flip()` when it swims left); category icons (`art/icon_*.json`, 8×8) are looked up
by name with `art_find()`. See the [sprite schema](art-schema.md).

## Radios

- **Bluetooth LE is passive**: the observer only listens. It therefore
  doesn't see scan-response data (which is where, for example, a GoPro puts
  its name).
- **Wi-Fi scanning is passive**: `wifi_scan.c` uses
  `WIFI_SCAN_TYPE_PASSIVE` and listens for beacons on each channel (IDF's
  default dwell; about 10 s a sweep, as Bluetooth takes turns on the radio), so the board sends nothing. An active
  scan would broadcast probe requests carrying the board's fixed factory
  MAC, which anyone sniffing them could follow. It never associates with a
  network.
- Both share one 2.4 GHz radio through ESP-IDF coexistence.
- **Promiscuous capture is off by default**: only the experimental
  deauth setting turns it on, and with it off there is no capture task or
  queue. On, it is receive-only: management frames only (the radio drops
  data frames), heard while the scan sweeps, while the radio waits between
  scans, and, with Radios on **Wi-Fi only**, during 6 s of our own channel
  hopping between scans (`esp_wifi_set_channel`). The scanner task
  switches it with Wi-Fi. Nothing is
  transmitted. Whether capture hears anything during an IDF scan is not
  yet confirmed on hardware; the per-channel counts logged every 30 s
  answer it. If the scan refuses to start with capture on, capture pauses
  during scans.

## Storage and privacy

Only the NVS namespace `fnc_settings` is written: screen timeout,
orientation, the deauth setting, and the ignore list (up to 32 raw
addresses, kept on the board). Sightings are held in RAM and never stored.
A sighting log is on the [roadmap](roadmap.md#6-sighting-log) and would be
off by default.

## Drone Remote ID

`components/remoteid` decodes what a drone broadcasts about itself (ASTM
F3411 / EN 4709-002): identity, position, height, speed, and where its
pilot is. It is pure C with no ESP-IDF dependencies. A Bluetooth 4 drone
sends one 25-byte message per advert and cycles through them; a Bluetooth 5
one sends a pack of several. Either way the picture builds up, so the
decoder merges each message into a `remoteid_t`.

`ble_scan` keeps a `remoteid_t` for up to four drones beside its results
table and hands a copy to the UI through `ble_scan_get_remoteid()`. The
detail screen shows it on a DRONE page. Authentication messages are
skipped, and nothing a drone says is verified. Wi-Fi Remote ID is not
decoded yet (roadmap milestone 4).

## Tests and CI

`tests/host/run.sh` compiles the classifier, behaviour and remoteid
components with the host compiler: 74 classifier cases (one or more
hand-built adverts or SSIDs per signature), 21 behaviour cases and 62
Remote ID decoder checks. There are no on-device tests.
CI is described under [Build and flash](build.md#continuous-integration).

## Repository layout

```
src/main.c              boot sequence
components/             the ten components above
signatures/             51 signature JSON files, and README.md listing them
art/                    sprites and 8x8 icons
tools/sigs/             signature compiler, catalogue generator and schema
tools/art/              sprite compiler and schema
tests/host/             host tests
docs/                   this site
platformio.ini          the two build environments
sdkconfig.defaults*     shared and per-board configuration
partitions.csv          flash layout
```
