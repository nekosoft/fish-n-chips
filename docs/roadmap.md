# Roadmap

Where fish-n-chips goes next, in an order that can be built one milestone at
a time on the board we have: the **T-Display S3**. It comes out of the
[detector review](detector-review.md) of 8 December 2026. The earlier phase
plan, with its research and reasoning, is kept in
[Research and history](plan-surveillance-detector.md).

## Milestones

Each one is shippable on its own and ends with something you can see on the
device. Sizes are rough: S is an evening, M a weekend, L more than that.

| # | Milestone | Size | State |
|---|---|---|---|
| 1 | Detector correctness | S | **done** |
| 2 | Explain what you see | M | **built, needs a look on the device** |
| 3 | Bluetooth reach and drone decoding | M | **in progress** |
| 4 | Raw Wi-Fi | L | |
| 5 | Catalogue growth and filters | M | |
| 6 | Sighting log | M | |
| 7 | Learning tools | L | |
| 8 | Release | M | |
| — | Navigation redesign | M | **parked**, see below |

### 1. Detector correctness (done)

Fix places where the firmware could miss or mislabel something it is
already able to recognise.

- [x] Classify the whole Wi-Fi scan (up to 96 access points), not only the
  32 strongest. Recognised ones always make it into the results table.
- [x] Classify every Bluetooth advert and relabel a device when its adverts
  change, for example a SmartTag that leaves its owner.

### 2. Explain what you see (built)

Make every detection teach something.

- [x] A short `about` line per signature, compiled into the firmware.
- [x] A detail screen for any row in ALERT or SNIFF: what it is, which rule
  matched, how confident, signal strength, how long it has been around.
- [x] A packet view: the advert split into labelled fields (flags, maker
  data with company ID, service data, name), and for Wi-Fi the name,
  address, channel with frequency, and security. The matched part is
  highlighted.
- [ ] Check the layout on the device, on both boards.

Done when: tapping a row answers "what is this and why do you think so?"
without the docs.

### 3. Bluetooth reach and drone decoding

- [x] Enable BLE 5 extended advertising and the long-range (coded) PHY on
  the S3. Still to do: confirm it against a device that sends them.
- [x] Decode Remote ID messages (ASTM F3411 / EN 4709-002): drone serial,
  position, height, speed, and the operator's location, on a DRONE page of
  the detail screen. Bluetooth only; tested with built messages and a
  made-up drone, not yet with a real one.
- [ ] Active scanning as a setting, off by default, to read names sent in
  scan responses (GoPro, some serial modules). It transmits, so the
  setting says so.

Done when: a Remote ID drone shows where it and its pilot are.

### 4. Raw Wi-Fi

Promiscuous capture with channel hopping.

- [x] Capture management frames while hopping channels 1 to 13, sharing
  the radio with Bluetooth: alongside the passive scan, and with our own
  hopper between scans when Radios is on Wi-Fi only. Behind the
  experimental **Deauth (exp)** setting (off / on, off by default), which
  replaced the *Drone WiFi RID* setting. Checked on the S3: capture hears
  frames during the passive scan as well as between scans, with none
  dropped.
- [x] Deauthentication-flood alert, experimental. It has not yet seen a
  real flood, so its thresholds are still guesses.
- [ ] Remote ID in Wi-Fi beacons and NAN frames, and the French beacon.
- [ ] Pwnagotchi and ESP-deauther beacons.
- [ ] Probe requests: which devices are looking for which networks.
- [x] A passive Wi-Fi scan, so the device transmits nothing at all (now the
  only mode).

Done when: a deauth attack from a test device raises an alert. (The device
already transmits nothing.)

To test it, in this order:

1. The host tests (`tests/host/run.sh`), with frames built byte by byte.
2. The router's own "disconnect this device" button: one real deauth, to
   check capture and parsing on the air. One frame should not alert.
3. A real flood against your own access point and client, from a laptop
   with an injection-capable adapter (`aireplay-ng`, `mdk4`). The ESP32
   can't send one: ESP-IDF refuses to transmit deauth frames.

Still to decide once it has seen real floods:

- The thresholds (`BEH_DEAUTH_*` in `components/behaviour/behaviour.h`).
- Severity: a red alert, as now, or an amber warning, since it targets a
  network rather than you.

### 5. Catalogue growth and filters

- [ ] Add: Genetec, Verkada, Avigilon, Axis; iBeacon and smart speakers
  (both off by default); Pwnagotchi by name.
- [ ] Test the Raven identifier range against a real unit or a capture
  before adding it.
- [ ] A `manuf_data_mask` rule kind, to tell an AirTag from other Find My
  devices.
- [ ] Settings: switch categories on and off; minimum confidence for an
  alert.
- [ ] Your own alert patterns for Wi-Fi names.

### 6. Sighting log

- [ ] A log in flash of matched devices only: category, confidence, signal,
  time since boot, salted-hash address. Off by default.
- [ ] A LOG screen with clear.
- [ ] Export over USB as CSV.

Done when: a walk can be reviewed afterwards, which is also what makes
field-testing the catalogue practical.

### 7. Learning tools

- [ ] Channel view: activity across the 2.4 GHz band, showing how Wi-Fi
  channels overlap and where the three BLE advertising channels sit.
- [ ] Signal finder: a live meter for one device, to walk toward it.
- [ ] Live capture over USB in a format Wireshark opens.
- [ ] Replay: recorded adverts played back through the classifier, on the
  host and on the device.
- [ ] A primer on this site: BLE advertising, Wi-Fi beacons, address
  rotation, what each tracker family broadcasts, each with an exercise.

### 8. Release

- [ ] Check the T-Display v1.1 on hardware.
- [ ] Merge to `main`, tag a first version.
- [ ] Web flasher with one image per board.

### Parked: navigation redesign

The two-button navigation is confusing: the buttons are named left and
right but sit one above the other, two navigation models are mixed, and
holds mean different things on different screens. The
[UI navigation review](ui-navigation.md) maps today's behaviour, lists the
findings and proposes three redesigns (the recommendation is "Next and
Select"). Parked on 8 December 2026 in favour of the radio work; to pick
up before the release milestone.

- [ ] Confirm the map against a board (checklist in the review).
- [ ] Choose a model.
- [ ] Rebuild HOME, the lists, the detail screen and SETTINGS on it, with
  an on-screen legend and confirmation for irreversible actions.
- [ ] Make touch mirror the buttons.

## What the S3 can do

The ESP32-S3 on the T-Display S3 has one 2.4 GHz radio shared between Wi-Fi
and Bluetooth LE.

| Capability | Used today | Planned |
|---|---|---|
| Wi-Fi access-point scan (name, address, channel, security, signal) | yes | — |
| Wi-Fi passive scan (listen only) | no, the scan is active | milestone 4 |
| Wi-Fi promiscuous capture: beacons, probe requests, deauth frames | beacons and deauth frames, when the experimental setting is on | milestone 4 (probe requests) |
| Channel hopping across 1 to 13 | inside the scan, and our own with deauth detection on and Radios on Wi-Fi only | — |
| BLE passive scan, legacy adverts | yes | — |
| BLE active scan (scan responses) | no | milestone 3 |
| BLE 5 extended advertising, 2M and long-range PHY | no (off in the build) | milestone 3 |
| Per-packet signal strength | stored, shown as a number | milestones 2 and 7 |
| 16 MB flash for a log | no | milestone 6 |
| 8 MB PSRAM for large buffers | enabled, unused | milestones 4 and 7 |
| Native USB for export and live capture | console only | milestones 6 and 7 |
| Touch screen, two buttons, battery reading | yes | — |
| Dual core at 240 MHz | yes | — |

Not planned, though the chip can: connecting to devices to read their
services, and transmitting of any kind. The detector stays a listener.

## Limits that need other hardware

No firmware change on the T-Display S3 will add these. Each needs a
different chip or an add-on board.

| Out of reach | Why | What would do it |
|---|---|---|
| 5 GHz and 6 GHz Wi-Fi | The radio is Wi-Fi 4 (802.11 b/g/n), 2.4 GHz only. Many cameras and most modern routers also use 5 GHz; ones that use only 5 or 6 GHz are invisible. | An ESP32-C5 board (dual-band) |
| Classic Bluetooth, including most documented card skimmers (HC-05, HC-06) | The S3 has Bluetooth LE only. | The original ESP32 (the T-Display v1.1 has one, with a different Bluetooth stack), or a dual-mode module |
| Zigbee, Thread, Matter over Thread | No 802.15.4 radio. | ESP32-C6 or ESP32-H2 |
| Sub-GHz: car key fobs, weather stations, alarm sensors, LoRa and Meshtastic, smart meters | Wrong band. | A CC1101 or SX1262 module |
| Cellular: IMSI catchers, cellular cameras and plate readers | Needs a cellular receiver. | A software-defined radio or a modem with diagnostic access |
| TETRA and other public-safety radio | 380 to 400 MHz, and encrypted. | A software-defined radio, for presence only |
| Ultra-wideband ranging (AirTag precision finding) | No UWB radio. | A DW3000 module |
| NFC and RFID | No reader. | A PN532 or similar |
| Location-stamped sightings, wardriving, telling "it follows me" from "we are both sitting still" | No GPS. | A GPS module on the I²C or UART pins |
| Real date and time | No clock chip and no network connection. | A GPS module, or setting the time over USB |
| Removable storage | No SD slot. | An SD breakout; flash covers a modest log |
| Sound or vibration alerts | No speaker or motor. | A piezo buzzer or motor on a spare pin |
| Direction finding | One fixed on-board antenna. | A directional antenna on a board with a connector |
| Wired and passive devices: cabled cameras, sensors that only listen | They emit nothing on these bands. | Not a radio problem: a lens finder, or looking |
| A true spectrum view (non-Wi-Fi, non-Bluetooth energy) | The radio reports packets, not raw spectrum. | A software-defined radio or an nRF24-style scanner |

## How to add to this

One milestone at a time, and inside a milestone one checkbox at a time.
For each: write or extend a host test, build both boards, flash the S3,
update the README, the changelog and this page. Recipes are in
[Developing](developing.md).
