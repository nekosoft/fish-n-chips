# Surveillance / tracker detector — plan

> Target state: a passive detector in the spirit of
> [SquachWatch-CYD](https://github.com/skizzophrenic/SquachWatch-CYD) running
> on the LilyGo T-Display v1.1 and T-Display S3.

## Status (2026-11-07)

| Phase | What | State |
|---|---|---|
| 0 | Protect what exists | done |
| 1 | Two boards, one repo | done |
| 2 | Port night-market features | done; night-market retired |
| 3 | Signature quality + compiler | done |
| 4 | Catalogue (38 signatures) | done |
| 5 | Settings + behaviour alerts | done, minus the sighting log |
| — | Redesign: cat home screen, touch-first | done |
| 6 | Promiscuous extras (Wi-Fi Remote ID) | not started |
| 7 | Release (web flasher) | not started |

**Where the project goes next is in `docs/roadmap.md`**, which replaces
the remaining phases below (6 and 7) with milestones. What the firmware
does today is in `README.md`; what changed and when is
in `CHANGELOG.md`. This file keeps the research, the reasoning and what's
left. Sections written before the work was done are kept as a record and
say so where the outcome differs.

## License boundary

SquachWatch-CYD is **GPL v3.0**. We take **architectural inspiration only**:

- No source code copied from their repo into this one.
- Signatures (OUIs, service UUIDs, SSID patterns, Remote ID framing) are
  **public facts** — we research them from first-party / IEEE / Bluetooth SIG
  / ASTM sources and build our own catalogue.
- Credit SquachWatch in the README as the inspiration.

If we ever want their actual code, the whole project has to flip to GPL. Decide once, decide out loud.

## Target device categories (mirror SquachWatch where our radios allow)

| # | Category                       | Radio            | On this board |
|---|--------------------------------|------------------|---------------|
| 1 | AirTag                         | BLE (observer)   | ✅            |
| 2 | Samsung SmartTag               | BLE              | ✅            |
| 3 | Tile                           | BLE              | ✅            |
| 4 | Google Find My                 | BLE              | ✅            |
| 5 | Ray-Ban Meta glasses           | BLE (+ Wi-Fi)    | ✅            |
| 6 | Axon body camera               | Wi-Fi (SSID/OUI) | ✅            |
| 7 | Flock camera                   | Wi-Fi            | ✅            |
| 8 | Ring camera                    | Wi-Fi            | ✅            |
| 9 | Nest / generic Wi-Fi cam       | Wi-Fi            | ✅            |
| 10| Bluetooth skimmer (HC-05/06)   | BLE / BT Classic | ✅ (BLE part) |
| 11| ShotSpotter / Raven            | Wi-Fi (if any)   | ❓ research   |
| 12| ALPR (unlabelled)              | Wi-Fi            | ✅            |
| 13| Drone Remote ID                | Wi-Fi promisc    | ✅ (opt-in)   |

### Explicitly out of scope on this hardware

- GPS wardrive / WiGLE export (no GPS)
- SD-card logging (no slot)
- Alarm buzzer (no speaker)
- Sub-GHz / 802.15.4 detection (needs CC1101 / ESP32-C5)

## Europe

Flock-style ALPR is mostly a US problem. In Europe the higher-value
targets are drones, Chinese / consumer cameras, and the GDPR posture of
the detector itself. All identifiers below are **leads to verify**
against primary sources (IEEE OUI registry, Bluetooth SIG assigned
numbers, EASA / ASD-STAN docs) before they land in `signatures/`.

### Additional categories

| # | Category                  | Radio      | Signal (to verify)                                                        | Severity |
|---|---------------------------|------------|---------------------------------------------------------------------------|----------|
| 14| EU Drone Remote ID        | BLE + Wi-Fi| EU 2019/945 / EN 4709-002, same transports as ASTM F3411: BLE service data `FFFA` (app code `0x0D`), Wi-Fi vendor IE OUI `FA:0B:BC` | warn |
| 15| French drone beacon       | Wi-Fi promisc | Legacy "signalement électronique" vendor IE, OUI believed `6A:5C:35`   | warn     |
| 16| Hikvision / Dahua camera  | Wi-Fi      | All OUI blocks registered to Hangzhou Hikvision / Zhejiang Dahua (pull from IEEE by company name) + setup SSIDs | warn |
| 17| Consumer cam (EU brands)  | Wi-Fi      | Setup SSIDs `Tapo_Cam_`, `EZVIZ_`, `eufy`, Xiaomi / Imou / Reolink setup APs | warn |
| 18| Tesla (Sentry Mode)       | BLE        | Phone-key local name `^S[0-9a-f]{16}[CDRP]$` — needs `name_regex` for BLE | info |
| 19| Axon Signal               | BLE        | Holster / lightbar trigger broadcast ("recording just started") — research UUID / manuf data | alert |
| 20| EU body cams              | ?          | Motorola VB400 / Reveal Media (UK), Zepcam (NL) — unknown if they advertise | research |
| 21| Micromobility (noise)     | BLE        | Lime, Tier/Dott, Bolt, Felyx, Check — tag `info` / hide, and exclude from "following you" logic | info |

Notes:

- **Drone Remote ID over BLE does not need promiscuous mode** — the
  normal BLE observer sees it. Ship the BLE rule early (Phase 4, first), keep
  only the Wi-Fi beacon/NAN path behind `promiscuous_rid` (Phase 6).
- **Ray-Ban Meta** sells EU-wide and draws more regulatory attention
  here than in the US — keep it as the fourth category.
- Hikvision / Dahua is `warn`, not `alert`: the reason is the UK
  government and the European Parliament removing them, not that each
  one is hostile.

### Relevant in Europe but undetectable on this board

State these in the README so users don't read silence as "all clear":

- Passive Wi-Fi/BLE tracking sensors (BlipTrack on roads / airports,
  retail footfall counters) — they only listen
- ANPR networks (UK, NL police, trajectcontrole) — wired / cellular backhaul
- IMSI catchers — need a cellular modem
- TETRA police radio (C2000 NL, Airwave UK) — 380–400 MHz
- Smart-tachograph remote enforcement — 5.8 GHz DSRC
- Any 5 GHz-only Wi-Fi camera — classic ESP32 is 2.4 GHz only

### GDPR / legal posture

- **MAC addresses are personal data** (cf. the Dutch AP's fine against
  Enschede for Wi-Fi tracking). The NVS detection log stores **only
  matched categories**, with the MAC truncated or salted-hashed, never
  unknown devices. Raw MACs stay in RAM only.
- **Germany TDDDG §5** restricts listening to radio traffic not meant
  for you. Broadcast beacons / adverts are generally fine; promiscuous
  frame capture is greyer — the `promiscuous_rid` notice should say so.
- **Strictly passive.** No deauth, jamming, or BLE spam features, ever
  — illegal under the Radio Equipment Directive and national telecom
  law, and the reason this device stays legal to carry.

## Settings model

Persisted in NVS (namespace `fnc_settings`), changed on the SETTINGS screen:

| Setting | NVS key | Default | Notes |
|---|---|---|---|
| Screen timeout | `scr_timeout` | 1 min | Backlight off after no input; any press or a new alert wakes it. |
| Upside down | `flip` | board default (`BOARD_UPSIDE_DOWN`) | Rotates display and touch 180°. |
| Drone WiFi RID | `promisc_rid` | **off** | Stored only: promiscuous capture is Phase 6. Turning it on shows the legal notice first. |
| Character | `character` | cat | Home-screen character: cat or fish. |
| Ignored devices | `mine` (blob of addresses) | empty | Filled by holding a row in ALERT / SNIFF; "Forget ignored (n)" clears it. |

Dropped from the original plan: `autostart_detector` (scanning now runs in
the background on every screen, so there is nothing to start) and
`log_enabled` (the sighting log isn't built; see TODO).

## Architecture

```
┌────────────┐   ┌─────────┐   ┌────────────────────┐   ┌──────────────────┐
│ wifi_scan  │   │         │ ┌>│ classifier         │ ─>│ ui               │
│ ble_scan   │ ─>│ scanner │─┤ │ (sigs → category)  │   │ HOME / SNIFF /   │
│ (later) rid│   │ (bg)    │ └>│ behaviour          │ ─>│ ALERT / SETTINGS │
└────────────┘   └─────────┘   │ (follow/spam/twin) │   └──────────────────┘
                               └────────────────────┘
                                      ▲
                      signatures/*.json ─ compiled to C by tools/sigs/compile.py
```

Category icons are 8×8 sprites drawn by the same sprite engine as the cat.

## File / module layout

```
signatures/             # one JSON per signature (38), with sources and caveats
art/                    # cute_cat, heart, fish_stall + icon_*.json (8×8)

tools/sigs/             # schema.md, compile.py → components/classifier/sigs.gen.{h,c}
tools/art/              # schema.md, compile.py → components/ui/art.gen.{h,c}

components/
  board/                # per-board pins, panel size, BOARD_* defines
  display/              # display.h + SPI (v1.1) and i80 (S3) backends
  input/                # buttons on both boards, CST816S touch on the S3
  wifi_scan/  ble_scan/ # the two radios
  scanner/              # background scan loop feeding classifier + behaviour
  classifier/           # pure matching logic, no I/O
  behaviour/            # following / BLE spam / evil twin
  settings/             # NVS-backed settings and the ignore list
  ui/                   # the four screens and the tap bar

tests/host/             # classifier (69 cases) and behaviour (21) tests, run in CI
docs/plan-surveillance-detector.md     # this file
```

## Signature JSON schema (sketch)

The schema as built, with every rule kind, is in `tools/sigs/schema.md`.
This was the starting sketch.

```jsonc
{
  "category": "airtag",
  "label": "AirTag",
  "icon": "airtag",           // sprite name under art/
  "severity": "info",         // "info" | "warn" | "alert"
  "match": {
    "radio": "ble",
    "any_of": [
      { "service_uuid": "FD5A" },
      { "manuf_data_prefix": "4C001216" }   // Apple + Find My type byte
    ]
  }
}
```

For Wi-Fi:

```jsonc
{
  "category": "flock",
  "label": "Flock camera",
  "icon": "flock",
  "severity": "alert",
  "match": {
    "radio": "wifi",
    "any_of": [
      { "ssid_regex": "^Flock-" },
      { "oui": "A4:C1:38" }
    ]
  }
}
```

`compile.py` validates, dedups, and emits a packed C table + `classifier_match()`.

### Known fixes to the Stage-1 signatures (all applied in Phase 3)

One outcome differs from what's written below: separated tags (`airtag`,
`smarttag_away`, `google_away`, `dult`) ended up `info`, not `warn`. A tag
away from its owner is common and harmless on its own; it alerts when the
Following detector says it has stayed with you.

- **`airtag.json` uses `FD5A` — that's believed to be Samsung's UUID**
  (SmartTag), not Apple's. Every SmartTag would currently tag as an
  AirTag. Move `FD5A` to `smarttag.json`; AirTag matches on manufacturer
  data only. Confirm against the SIG assigned-numbers list.
- **`4C0012` is too broad**: it matches every Apple Find My advertiser
  (iPhones, AirPods, third-party Find My tags). The byte after `12` is
  the payload length — `0x19` (full key, separated-from-owner) vs `0x02`
  (short, near owner). Use `4C001219` for the interesting case.
- **`tile.json`**: add `FEEC` alongside `FEED` (both assigned to Tile).

### Schema extensions (`tools/sigs/schema.md` + `compile.py`) (done in Phase 3)

All four landed, plus match `priority`. Still missing: a
`manuf_data_mask` / `service_data_mask` rule kind (see Phase 4 gaps).
Why they were needed:

| New rule / field       | Needed for                                                      |
|------------------------|-----------------------------------------------------------------|
| `service_data_prefix`  | UUID16 + leading service-data bytes. Google Find My (`FEAA` + frame `0x40`/`0x41`), Remote ID (`FFFA` + `0x0D`), SmartTag state |
| `name_regex` (BLE)     | Tesla phone-key names, skimmer module families                  |
| `all_of` / nested groups | OUI **and** SSID pattern together — big false-positive cut for camera categories |
| per-rule `confidence`  | Lets the UI distinguish strong hits (Flock BLE name) from weak ones (Amazon OUI) |

### Behavioural detections (`components/behaviour`, not JSON)

The first three are built (thresholds under Phase 5); deauth floods wait
for Phase 6.

- **"Following you"**: same tracker ID seen continuously for more than
  ~20–30 min. Separated AirTags rotate keys only ~daily, so time-based
  persistence works without GPS. Exclude micromobility (see Europe).
- **BLE spam**: bursts of Apple Continuity `4C000F` / `4C0007` from many
  random MACs (Flipper "popup" attack).
- **Evil twin**: one SSID across BSSIDs with different vendor OUIs, or
  mismatched open/WPA security.
- **Deauth floods**: promiscuous only — lives behind `promisc_rid`.

## Phase plan

Supersedes the original Stage 1–6 plan. Stage 1 (classifier infra +
AirTag / Tile / Flock) is done. fish-n-chips becomes the single repo
for **both** boards; the sibling `../night-market` (T-Display S3
prototype) is folded in and retired.

Decisions baked in:

- fish-n-chips is canonical; night-market is archived after Phase 2.
- Touch on the S3 maps onto the existing button `input_event_t`s — the
  UI stays button-first so it behaves the same on both boards.
  *Reversed by the redesign:* the S3 is now touch-first (tap bar, tap and
  long-press on rows); the two buttons still reach everything, which is
  how the v1.1 is driven.
- BLE drone Remote ID jumps the catalogue queue (cheap, EU-relevant).

### Phase 0 — protect what exists (done)

- Commit fish-n-chips' Stage-1 work (classifier, scanners, signatures,
  `tools/sigs/`, this plan) on a branch.
- `git init` night-market and commit it as-is, so the port has a
  reference and a rollback point.

### Phase 1 — two boards, one repo (done)

Both envs build in CI. Only the S3 has been run on hardware since; the
v1.1 check is on the TODO list.

1. PlatformIO envs `tdisplay` + `tdisplay_s3`, per-board
   `sdkconfig.defaults` overlay (CPU, flash size, PSRAM, USB console)
   and partition table, `BOARD_*` define.
2. Display backends behind `display.h`: `display_spi.c` (v1.1, current)
   and `display_i80.c` (ported from night-market `main.c`).
   `DISPLAY_W/H` come from the board: 240×135 vs 320×170.
3. Input backends emitting `input_event_t`: v1.1 GPIO 0/35; S3 GPIO 0/14
   + CST816S touch (with night-market's rotation + phantom-touch filter).
4. `ui.c` layouts derived from `DISPLAY_W/H` instead of fixed coords.
5. Done = both envs build, flash, and run menu + Fish + Kawaii.

### Phase 2 — port night-market features (done)

The menu, Fish and Kawaii modes this phase kept running were later
removed by the redesign.

- Cat mode (cute_cat / heart / fish_stall sprites into `art/`).
- Detector with HITS / SNIFF tabs becomes `MODE_DETECTOR` (old Stage 2).
- Per-match `ESP_LOGI` in the scanners.
- Review + merge night-market's extra signatures (Phase 3 fixes apply).
- Archive night-market with a pointer README.

### Phase 3 — signature quality + compiler (done)

1. Apply the known fixes (see "Known fixes to the Stage-1 signatures").
2. Schema extensions (see table above) **plus match priority** —
   the table is currently emitted alphabetically, which is how the
   `FD5A` collision happened. Lets AirTag split into "AirTag
   (separated)" `4C001219` (warn) vs "Apple Find My" `4C0012` (info).
3. Noisy rules from night-market: drop SmartTag `7500` and Google
   `E000` (match every Samsung / Google device); Google → `FEAA` +
   frame type, Fast Pair `FE2C` as info; Ring / Nest `alert` → `warn`.
4. Wi-Fi scan timing (`wifi_scan.c` custom `scan_time.active`): use the
   defaults when BT is enabled — IDF warns, and scans return few APs.

### Phase 4 — catalogue (done)

38 signatures, each checked against primary sources where one exists
(Bluetooth SIG assigned numbers, IEEE MA-L registry, Google FMDN spec,
IETF DULT draft, OpenGoPro / Hak5 / Tapo / EZVIZ / Ring docs, Flipper and
Tesla source, the Apple and Samsung tracker papers), each with sources
and caveats in its `notes`, each with an 8x8 icon. `tests/host/run.sh`
pins the expected classification of 62 hand-built adverts / SSIDs and
runs in CI.

Corrections to earlier beliefs: Chipolo's "0x060A" is IQAir; Flock's
"FlockAP-" SSID and Nest's setup SSIDs had no source; `00:13:37` is not
Hak5's; documented gas-pump skimmers use classic Bluetooth, which a
BLE-only scanner cannot see.

Deliberately left out, and what it would take:

| Gap | Needs |
|---|---|
| Micromobility noise suppression | No operator identifiers are public; capture adverts in the field |
| AirTag vs other Find My device (status bits 4-5), DULT separated bit, SmartTag state nibble | A `manuf_data_mask` / `service_data_mask` rule kind |
| Axon Signal payload, Raven sensors, Motorola VB400 adverts | Over-the-air captures (Raven UUIDs are GATT-only) |
| GoPro "GoPro XXXX" name | Active BLE scanning (it's in the scan response) |
| Wi-Fi Remote ID (beacon / NAN), French 6A:5C:35 beacon | Promiscuous mode — Phase 6 |
| BLE spam (Flipper popups) | Behavioural detector — Phase 5 |
| Reveal Media / other MA-M, MA-S blocks | The IEEE MA-M / MA-S lists (download blocked during research) |
| Eufy, Garmin, newer Nextbase cameras | No documented setup AP |

### Phase 5 — settings + behaviour (done, minus the log)

- `components/settings` (NVS `fnc_settings`): Start in Detector, Upside
  down (now a runtime setting; `BOARD_UPSIDE_DOWN` is only the default),
  Drone Wi-Fi RID (stored for Phase 6, behind a legal notice), and the
  "mine" list. UI: Settings menu mode.
- `components/behaviour`, host-tested with simulated time
  (`tests/host/test_behaviour.c`):
  - **Following**: a `tracker` category seen ≥ 20 min, in ≥ 4 of the
    5-min buckets, still near; a 10 min gap restarts it. Threshold is
    fixed for now. No GPS, so a tag parked next to you while *you* sit
    still also qualifies — that's what "mine" and the `?` are for.
  - **BLE spam**: ≥ 4 distinct addresses sending pairing-popup adverts
    within 5 s.
  - **Evil twin**: one SSID open + secured (strong) or from two vendors'
    OUIs (weak).
- Detector pins alerts as red rows; hold right marks a tracker as mine.
- **Not built: the sighting log** (see TODO).

Changed since by the redesign: "Start in Detector" is gone (scanning is
always on); "mine" became **ignore** and works on any device, not only
trackers (the NVS key is still `mine`).

### Redesign: cat home screen (done)

Usability pass after using it on the S3: the menu of nine modes was
replaced by four screens.

- **HOME** = the night-market cat; mood = calm / curious `?` / alarmed `!`
  from `assess()` (serious = behaviour alerts + warn/alert matches;
  notable = info matches of medium+ confidence; ignored devices never
  count). The cat reacts to what's *new*: `?` for 10 s, `!` for 30 s or
  while a behaviour alert is active. The top bar counts trackers and Apple
  Find My devices heard in the last minute. Tap the cat to pet it.
- The bar **HOME | SNIFF | ALERT (n) | SET** is on every screen and is
  tappable on the S3.
- **ALERT** (old Detector HITS) lists only what is raising an alert now:
  behaviour alerts, then warn/alert matches heard in the last minute, with
  what triggered each. When empty it explains why it's quiet.
- **SNIFF** (old SNIFF tab) lists everything, matched first, in the same
  big rows as ALERT; unmatched rows get a BT / WiFi icon and label.
- **SETTINGS**: screen timeout, upside down, drone Wi-Fi RID, forget ignored.
- **Ignore** replaces "mine": hold any row in ALERT or SNIFF. An ignored
  device never alerts and is never reported as following.
- Separated tags are `info`; they alert through the Following detector.
- Scanning runs in the background (`components/scanner`) on every screen.
- Backlight timeout (default 1 min); the waking press is swallowed; a new
  serious alert wakes the screen.
- Removed: menu, Wi-Fi / BLE scan modes, ESP-NOW remote, Fish, Kawaii
  Face, Tracker Watch, Detector (split), and their sprites.

### Phase 6 — promiscuous extras (not started, 3–5 h)

- Wi-Fi Remote ID (`FA:0B:BC`) + legacy French beacon, deauth-flood
  detection — behind `promisc_rid`, notice mentions TDDDG §5.
- Share the radio with the background Wi-Fi scan (ESP-NOW is gone, so
  there's no station traffic to tear down).

### Phase 7 — release (not started, 2–3 h)

- [x] README: supported boards, SquachWatch credit, what this **can't** detect.
- [ ] Merge `feat/detector-stage1` into `main`; tag a first version and
  move the CHANGELOG's "Unreleased" under it.
- [ ] Web-serial flasher (`esptool-js`, GitHub Pages) with one image per board.

## TODO

- [ ] **Field test the Phase 4 catalogue on the S3**: walk somewhere busy,
  compare ALERT against SNIFF, note misses / false positives
  per signature (only Apple FM, Apple away and Google tag have been seen
  on real devices so far).
- [ ] **GDPR-safe sighting log** (deferred from Phase 5): NVS ring buffer of
  ~128 *matched* devices only (category, confidence, RSSI, time,
  salted-hash address), each device at most once an hour, a Log screen
  with clear. **Off by default**, toggle in Settings.
- [ ] **Flash and check the T-Display v1.1** (built, never run since Phase 1):
  rotation offset (Y 52), home cat at 2x + bar at scale 1, ALERT / SNIFF /
  Settings rows at 240 px, two-button navigation.

## Open questions

- Do we want a buzzer later? Would need external hardware; defer.
- Should the Following threshold (20 min) be a setting? Fixed for now.

Settled: the fourth category question (the whole catalogue landed in
Phase 4, camera glasses included), and scan scheduling (`components/scanner`
runs both radios in the background).

## Legal note

Promiscuous Wi-Fi capture is **restricted in some jurisdictions**. The Settings screen shows a short notice before enabling it. Default is off; the user flips the toggle, confirming they understand. The toggle is stored but does nothing until Phase 6.
