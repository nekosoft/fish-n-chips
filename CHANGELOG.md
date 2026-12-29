# Changelog

What changed in fish-n-chips, newest first. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Releases are git
tags (`v0.1.0`, ...); within a release, entries are grouped by the piece of
work they belonged to.

## Unreleased

## 0.1.6 (2026-12-29)

SNIFF sorting and sections, Radios modes without a restart, an S3 memory
fix, experimental deauth detection, and 3D-printable cases. T-Display S3
only: the v1.1 stays on 0.1.5.

### T-Display v1.1 held back (2026-12-29)

Changed
- This release has no T-Display v1.1 image: none of its changes have run
  on a v1.1 yet, and the v1.1 has no PSRAM for the S3's memory fix. Flash
  a v1.1 with 0.1.5. The release workflow takes the boards to publish
  from `RELEASE_BOARDS` (`.github/workflows/release.yml`), and
  `tools/pio/release_images.py` has a `--boards` option. The v1.1 still
  builds in CI.

### Deauth floods, experimental (2026-12-29)

Added
- **Deauth (exp)** in SETTINGS, **experimental and off by default**:
  off / on. Off, the board doesn't capture anything and works as before.
  On, it listens to Wi-Fi management frames while Wi-Fi scans (best
  effort); with Radios on Wi-Fi only it also hops channels between scans,
  so it alerts sooner. The first time it is turned on it shows a notice
  that it is experimental, untested against real attacks, can miss floods
  or alert on busy networks, and works best with Radios on Wi-Fi only. It
  takes the place of the hidden Drone WiFi RID row and its notice.
- **Deauth** behaviour alert (with the setting on): someone flooding a Wi-Fi network with
  deauthentication or disassociation frames, which knocks its devices
  off. A red row in ALERT (it counts towards the bell and wakes the
  screen), a network-name row in SNIFF. DETAIL shows the network,
  channel, frames a second, broadcast or aimed, the devices hit (address,
  maker where a signature knows it, how many frames), "probably forged"
  with the signal difference from the network's own beacons, its
  security, what protects against it, and that the detector is
  experimental. Hold the row to ignore the network name.
- Capture is promiscuous mode, receive only, management frames only
  (data frames are dropped by the radio). The scan and the network list
  are as before.
- With the setting on, the log shows, every 30 s, how many beacons, deauths and disassocs each
  channel heard, while scanning, hopping or idle, to measure how well
  capture works on the hardware.
- `components/wifi_frames`: an 802.11 management-frame parser as pure C,
  with host tests (`tests/host/test_wifi_frames.c`). The detector's host
  tests cover a flood, a router kicking one client, roaming, a forged
  flood and network names.

Changed
- T-Display v1.1: the ring buffer runs from flash, to make IRAM room for
  capture.

Not yet tested on hardware or against a real flood; the thresholds
(`BEH_DEAUTH_*` in `components/behaviour/behaviour.h`) are starting
guesses.
### Radio modes, switched live (2026-12-29)

Changed
- **Radios** in SETTINGS has four values: off, on (both), Wi-Fi only and
  BT only. Off is still the default. It
  takes effect at once: no restart. Booting with the radios off still
  starts nothing; a radio is set up the first time it is wanted, and
  after that only switched on and off (Wi-Fi stops scanning, the
  Bluetooth observer stops; neither driver is shut down).
- A radio switched off forgets what it heard: its devices leave SNIFF and
  ALERT, and following, popup-spam and evil-twin alerts from it stop.
- With one radio off, ALERT and SNIFF say which along the bottom, an empty
  ALERT says what can't be detected, and the home screen's top bar says
  *BT off* or *Wi-Fi off* while all is quiet.
- The setting is stored under a new key; a board that had the radios on
  starts in *on*.
- The log says when the radios change, with the free internal heap.

Fixed
- T-Display S3: in a busy place (200+ access points) the internal heap
  was down to under 200 bytes with both radios on. Wi-Fi and Bluetooth
  buffers now live in PSRAM, which leaves about 37 KB free.
- A radio that fails to start logs it and stays off, rather than
  restarting the board.

### SNIFF sort and filter (2026-12-29)

Added
- SNIFF has a row at the top that changes the order: strongest signal
  first (the default), weakest first, A-Z, Z-A, only Wi-Fi, only
  Bluetooth. Matched devices stay at the top in every order. Select it and
  hold top, or tap it, for the next one. Kept until power-off.
- SNIFF opens with that row selected; tap bottom to step down to the first
  device.
- SNIFF's sections each have a divider line with a count: MATCHED (devices
  a signature recognised, and network-name rows), OTHERS, and IGNORED.
  They're full-size text: MATCHED in yellow, OTHERS in light blue, IGNORED
  in grey. Empty sections have none. The cursor skips the dividers.
- In A-Z and Z-A, devices with no name (a bare address, a hidden network)
  go after the named ones, strongest first.
- `components/ui/list_order.c`: the list order, sections and scrolling as
  pure C, with host tests (`tests/host/test_list_order.c`).

Changed
- Coming back from a device's detail screen to SNIFF or ALERT selects that
  device again, even if the list has moved meanwhile.
- The tour has one more SNIFF step: it explains the order row and has you
  tap bottom to step down to a device. Its panel sits at the bottom of
  SNIFF, so the list's top rows stay in view.

Fixed
- The tour's SNIFF text was cut off ("...to see what i").

### 3D-printable cases (2026-12-28)

Added
- `cases/`: fishbowl keychain cases for the T-Display S3 as STL files, one
  set for the Touch version and one for the 1.9″ non-touch version, each in
  a bubble and a shark style, as colour parts and as one colour, with print
  and assembly notes. Named versions (toby, yianna, jocasta) are in
  `cases/named/`. Linked from the README.
- Releases carry one zip per case (`fish-n-chips-case-<board>-<style>.zip`,
  built by `tools/cases/zip_cases.py`), linked from the case READMEs.

## 0.1.5 (2026-12-28)

Bigger text on the T-Display v1.1, and the signature catalogue readable on GitHub.

### Bigger text on the T-Display v1.1 (2026-12-28)

Changed (T-Display v1.1 only; the S3 is unchanged)
- Text the S3 shows at 1x is 2x on the v1.1's smaller screen: the
  start-up screen, SETTINGS, About, the line under "All quiet" and "Radios
  off", popups, the detail screen's severity and button strip, the
  ignore questions, and the line on a surveillance catch.
- SETTINGS rows have shorter labels (Timeout, Surveillance >) and scroll,
  five at a time, with a scroll bar.
- The yes/no questions fill the screen, with "hold top: yes" in the
  status bar.

Fixed (T-Display v1.1)
- The "No alerts right now" popup and the ignore questions ran off the
  screen; the detail screen's three button labels overlapped; the tour's
  step counter and the catch screen's signal line overlapped other text;
  a long tour task ran off the panel. In SETTINGS the tour's panel no
  longer covers the row it is talking about.

### Signature list in the repo (2026-12-27)

Added
- `signatures/README.md` lists every signature and the devices it
  matches, and `signatures/details.md` every identifier it uses, with
  notes and sources, so the list can be read on GitHub as well as on the
  docs site. `tools/sigs/compile.py` rewrites it, and a
  pre-commit hook fails if it's out of date.

Changed
- The docs site's Signature catalogue and Signature details include
  those files instead of building their own.
- Pages in `docs/` that show a file from elsewhere (changelog, schemas,
  README sections, the catalogue) now read on GitHub as a link to that
  file, instead of a bare `--8<--` line. `tools/docs/hooks.py` expands
  them when the site is built.

Fixed
- The architecture diagram renders on GitHub again: its dotted
  compile-step arrows used a label syntax GitHub's Mermaid rejects.

## 0.1.4 (2026-12-27)

About, in SETTINGS.

### About (2026-12-27)

Changed
- The version and author credit at the foot of SETTINGS covered the last
  row. It's gone; a new **About >** row opens a page with the firmware's
  name, version, author, licence and source.

## 0.1.3 (2026-12-27)

The radios start off.

### Radios off (2026-12-27)

Added
- **Radios** in SETTINGS, and they start **off**: a new or erased board
  is a pet only until its owner turns them on. With the radios off,
  neither Wi-Fi nor Bluetooth is started, so nothing is detected (the top
  bar says *radios off*, ALERT and SNIFF say so too) and the battery lasts
  much longer. Changing it restarts the board; it stays as set across
  restarts.

## 0.1.2 (2026-12-27)

The battery reads right.

### Battery (2026-12-27)

Fixed
- The battery showed 0% with a healthy cell. The reading now goes through
  the chip's ADC calibration to millivolts and a LiPo discharge curve to
  percent, instead of a straight line over raw counts that put a full
  cell at the bottom. Above 4.35 V (USB power, which props up the battery
  line) the corner says USB.
- The percentage no longer flickers (3% <-> 4%): the voltage is averaged
  over ~16 s and the shown number only moves once the reading is 2 points
  away. The voltage is logged every 30 s.
- On the S3, GPIO 15 (LilyGo's PIN_POWER_ON) is held high, so the board
  stays powered when it runs from the battery alone.

### Fewer Actions minutes (2026-12-27)

Changed
- CodeQL runs weekly and by hand instead of on every push and pull
  request: it was three quarters of the private repo's Actions minutes
  (~25 min a run), and without Advanced Security its findings only go to
  an artifact. It now caches PlatformIO like the build does.
- Docs-only changes skip the firmware build, the SBOM scan and Semgrep;
  lint (with the gitleaks secret scan) still runs on everything.
- A newer push to a pull request cancels the CI or Semgrep run it
  replaces, and run artifacts are kept for 14 days.

## 0.1.1 (2026-12-27)

The fish is the default pet, and releases build themselves.

### Fish by default (2026-12-27)

Changed
- A new or erased board starts with the fish, not the cat. Boards that
  already chose a pet keep it.

### Never-stale versions and release images (2026-12-27)

Changed
- The version on screen is never stale: a pre-build script reconfigures
  the build whenever `git describe` changes. Before, an incremental build
  after a tag or a commit kept the old label.

Added
- Release images workflow: pushing a `v*` tag builds both boards from a
  fresh checkout and attaches one ready-to-flash image per board (and
  `SHA256SUMS`) to the GitHub release. `tools/pio/release_images.py` does
  the merge (byte for byte what `esptool merge-bin` makes) and refuses
  images that don't carry the tag's version.

Docs
- Build and flash: releases carry a ready-made image per board, flashable
  from a browser, and how a release is made.

## 0.1.0 (2026-12-27)

The first release, for the boards handed out at workshops: passive on both
radios, with the guided tour, two alert tiers and surveillance mode.

### Release (2026-12-27)

Changed
- Platform bumped to pioarduino 55.03.313, so ESP-IDF 5.5.5 -> 5.5.6 (bug
  and security fixes, no code changes needed). Closes the platform watch
  issue for this series; the 61.x series (a new ESP-IDF) is left for later.

Added
- The release shows on the splash ("v0.1.0  booting...") and at the foot of
  SETTINGS, taken from `git describe` at build time, so a board can say
  which release it runs. Builds between tags show e.g. `v0.1.0-3-gabc1234`.

### Credit (2026-12-27)

Added
- `LICENSE`: GPL-3.0-or-later, like SquachWatch. The README's new Licence
  section says what that means in practice and names the third-party
  parts (the BSD screen font, Apache-2.0 ESP-IDF and NimBLE).
- Author credit: Yianna Paris, aka punk_fairybread. On the splash screen
  ("by punk_fairybread", now up for 1.5 s so it can be read), at the foot
  of SETTINGS, at the top of `src/main.c` and in the README's credits.

### Silent on Wi-Fi too (2026-12-27)

Changed
- The Wi-Fi scan is passive: it listens for beacons and sends nothing. The
  active scan broadcast probe requests with the board's fixed factory MAC,
  so anyone sniffing them could follow the board. With Bluetooth already
  passive, the device now transmits nothing over the air. A sweep takes
  about 10 s instead of 4 (Bluetooth shares the radio), and finds more
  access points: about 200 in a busy spot, where the active scan found 100 to 170.

Docs
- Build and flash: erase before flashing a board for someone else, so it
  doesn't carry the last owner's settings and ignore list. The device
  checklist starts from an erased board too.

### Guided tour (2026-12-26)

Added
- SETTINGS → "Take the tour >": a short guided demo that doubles as a
  tutorial. A panel over the real screens says what to do, and when you
  press the right button it really happens: the frame moves, SNIFF opens,
  back goes back, the food drops. Quiet, amber and red are shown with the
  bell, pet and lantern reacting. It starts with the fish (bowl and lantern
  on show); you choose the fish or the cat the real way, on SETTINGS'
  Character row, then feed it. Leaving early (hold bottom) puts the old pet
  back. Wrong buttons get a
  hint; the screen stays on.
- `s_level_override`: one way to show an alert level without a real alert,
  used by the tour and the lantern bench demo.

### Readable surveillance screens (2026-12-26)

Changed
- The lantern stays lit for as long as an alert is around (red while
  anything high is, amber while anything medium is), not only for the 30 s
  the fish is startled. No glow around it any more: in red alert the light
  flashes fully on and off; for a medium alert it stays a solid amber.
- The FEED icon is a heart, and the cat gets treats too: a fish, a donut
  and a fish (`art/treat_fish.json`, `art/treat_donut.json`) drop onto the
  street, and the cat trots to each one, munches it (bobbing, the treat
  turning to crumbs) and gets a heart. Not while alarmed. Treats and fish
  food are drawn in front of the pets, so you can see them being eaten.
- HOME's top line no longer gets cut mid-phrase at 2x ("something nearby,
  7" — the 7 is trackers heard in the last minute): the curious mood reads
  "new nearby", and if the line is too long the Apple count goes, then the
  tag count, never half of one.
- The bell has no count any more (it looked bad): its colour says there's
  an alert, red or amber, and ALERT's status line gives the number.
- The dim pond's text is 2x and brighter: "SURVEILLANCE 3h12m", catches
  and nibbles, battery, last run, and the last catch or nibble. The bottom
  line always says how to get out, "hold bottom: exit" (it used to say
  "hold: reel in", but hold top does nothing there).
- The catch card has "tap: put away" at 2x along the bottom, with the
  signal and age beside it.
- The Upside down setting is gone: the orientation is fixed per board
  (`BOARD_UPSIDE_DOWN`, rotated, as the device is held).
- The Drone WiFi RID row is hidden until Wi-Fi Remote ID capture exists
  (roadmap milestone 4); `-DFNC_DRONE_WIFI_RID` shows it and its legal
  notice again. Drone Remote ID over Bluetooth is detected as before.
  SETTINGS has four rows.
- In SETTINGS, the surveillance row reads "Start surveillance >" and, like
  the Ignored row, is cyan: rows that do something look different from rows
  that hold a value. The status bar hint follows the row ("hold top:
  start", "hold top: open", "hold top: change").
- "Forget ignored (n)" becomes "Ignored (n) >", a list of the ignored
  network names and devices: stop ignoring one (hold top, confirm) or Clear
  all. Devices are named by what they were recognised as, now saved with
  them (`mine_cat` in NVS); older entries say "device".

### Bench demo and device checklist (2026-12-26)

Added
- `-DFNC_DEMO_CATCHES` build flag: starts in surveillance mode and plays
  one catch card of each kind, two at once, and a nibble, so every card can
  be checked on the bench. Off by default; never ship a build with it.
- `-DFNC_DEMO_LANTERN` build flag: steps the alert level quiet, medium,
  high every 20 s, to see the bell, the mood and the lantern react.
- `tests/device-checklist.md`: the scenarios to run on a T-Display S3
  before tagging a release, including the catch cards (D1–D14).

### Cameras and plate readers for Germany and the Netherlands (2026-12-26)

Added
- Professional CCTV, medium (warn), by IEEE address prefix: Axis, Bosch
  Security Systems, Mobotix, Dallmeier, Hanwha Vision (and Samsung
  Techwin), Verkada, Avigilon, Uniview. Bosch, Mobotix and Axis lead the
  German market; Dallmeier and Mobotix are German makers.
- Plate readers and traffic enforcement, high (alert): Genetec (AutoVu),
  Jenoptik (low confidence), Sensys Gatso (the Dutch average-speed
  programme), Arvoo (Dutch ANPR) and Q-Free (low confidence).
- 17 classifier tests, including look-alikes that must not match (Robert
  Bosch's car and tool blocks, the unrelated Japanese GENETEC Corporation).

Changed
- Motorola (Wi-Fi and BLE) goes back to medium: its blocks also cover
  ordinary two-way radios (security staff, events), and all its rules are
  low confidence.

Not added: Tuya (its prefixes are in every smart plug), Vitronic (only
sub-blocks, which a 24-bit rule can't match). Professional cameras are
mostly wired, so they only show up when they run a Wi-Fi access point.

### Two alert tiers (2026-12-26)

Changed
- Alerts have two tiers. **High** (severity alert, and behaviour alerts):
  red bell, the character alarmed, the lantern red and pulsing. **Medium**
  (severity warn: home cameras, Flipper, drones, serial modules): amber
  bell, the character curious for 30 s, the lantern amber while one is
  around. Both are listed in ALERT, wake the screen and are
  surveillance catches (amber card for medium).
- Camera glasses (Meta, Spectacles), Motorola police kit (Wi-Fi and BLE)
  and drone Remote ID move from warn to alert, so they are high.

### Lantern and feeding in the fish bowl (2026-12-26)

Added
- A fourth icon at the bottom of the rail, FEED: a pinch of eight bright
  orange and gold flakes falls into the bowl and drifts down. The fish swims
  over at its normal pace, stops nose to the nearest flake, bobs and nibbles
  it smaller while little bubbles rise, then it's gone with a heart.
  Uneaten flakes settle on the sand and go after 10 s. An alarmed fish
  ignores food; the cat gets a fuss instead.
- A ship's lantern on the left of the fish's bowl (handle, brass-rimmed
  cap, caged glass), standing in the sand with weed wrapped round it: dark until something raises an alert, then its glass
  pulses red. `art/lantern.json`.

### Evil twins: quieter, explained, ignorable (2026-12-26)

Changed
- Only a strong evil twin (one name both open and secured) raises an alert.
  A weak one (radios from different makers under one name, as big office
  and venue networks look) is listed in SNIFF as information.

Added
- A detail page for an evil twin: why it was flagged, and the access points
  using the name grouped by maker prefix, each with channel, signal and
  security (open ones in amber).
- Ignore a network by name (up to 8), from the twin's detail page or a long
  press on its row. Forget ignored clears these too.
- Wi-Fi news, information only: a new access point for a network name whose
  others have been around for 5 minutes ("NEW AP?"), and one address heard
  twice at once on another channel or with other security ("CLONE?"). Both
  show in SNIFF and on the network's page, where the access point is marked.

### Icon rail and one button rule (2026-12-26)

Changed
- The detail screen's text is twice the size. Pages scroll under a fixed
  header (icon, label, severity), with a scroll bar: tap bottom for the
  next screenful and, at the end, the next page; tap top to go back. On
  touch, tap the lower or upper half of the text.
- The status bar along the top is twice the size, and titles are shortened
  to fit (the rail says which screen you're on).

Changed
- The buttons follow one rule on every screen. They sit one above the
  other: top = up, bottom = down, hold top = open or select, hold bottom =
  back out one level
  (DETAIL goes back to its list, not straight HOME). HOME needs a hold to
  open a screen; SETTINGS needs a hold to change a row, so a stray tap no
  longer restarts the board (Upside down) or wipes the ignore list.
- Ignoring a device from its detail screen asks first.
- Hold bottom on HOME turns the screen off.
- HOME's top line briefly says what the buttons do ("hold top: SNIFF",
  "tap: pick a screen") after each tap and on arriving, then goes back to
  the usual status.
- Backing out to HOME frames the icon of the screen you left, so stepping
  carries on from there; SETTINGS reopens on the row you were last on.
- Picking the bell with nothing alerting (hold top on HOME, or a tap on
  it) stays put and shows "No alerts right now" for 2 seconds.
- In code, the buttons are `BTN_UP` / `BTN_DOWN` (were `BTN_RIGHT` /
  `BTN_LEFT`, which didn't match how the board is held).
- On-screen hints for the buttons, also on the touch board.

Changed
- The navigation bar along the bottom (HOME | SNIFF | ALERT | SET) is now a
  column of three icons down the right-hand edge: a magnifier, a bell and a
  gear, with a white frame round the current one. HOME is reached by
  holding the bottom button. The bell still turns red with an alert. Screens get
  the full height; on the S3 the lists show 8 rows instead of 7.

Added
- `art/nav_*.json`: the rail icons.

### Surveillance mode (2026-12-13)

Added
- Surveillance mode, started from SETTINGS, for long runs on the battery.
  The screen sits dim (3% backlight, redrawn once a second) on a night-time
  pond with a bobber, how long the line has been in, catches, nibbles and
  the battery. A new alert is a catch: full brightness for 30 seconds, the
  fish on a hook, the device's icon and label, and a line about it picked
  by kind (camera, glasses, body cam, Flock, drone, hacking tool, skimmer,
  tracker following you, BLE spam, evil twin). A new notable device is a
  nibble: the bobber twitches and names it, and the screen stays dim. Tap
  to peek or put a catch away, hold to reel in.
- The run (minutes, catches, battery) is saved every 10 minutes, and the
  next run shows how long the last one lasted. The mode survives a restart.
- Bobber and hook sprites.

Changed
- A new behaviour alert (following, BLE spam, evil twin) now wakes the
  screen and alarms the character, as a new alert from a single device
  already did.
- SETTINGS rows are a little shorter on the S3 so six fit.

### BLE spam that a crowd doesn't trip (2026-12-09)

Changed
- BLE spam counts only senders that are new, close (−70 dBm or stronger)
  and asking for a popup, and needs 6 of them within 5 seconds (was any 4
  popup-pattern senders). Paired AirPods and Fast Pair devices outside
  pairing mode no longer count, so a conference hall full of earbuds stays
  quiet.

Added
- The log names every popup sender once: address, popup kind, signal, and
  whether it counts or why not. An episode's first line breaks the senders
  down by kind.
### Bluetooth reach, milestone 3 (in progress)

Added
- T-Display S3: the Bluetooth scan also hears BLE 5 extended adverts and
  the long-range (coded) PHY. The packet view says when an advert was
  extended or long-range, and when it was longer than the 31 bytes kept.
  Not yet tested against a device that sends them.
- Drone Remote ID decoding (Bluetooth): a DRONE page on the detail screen
  with the drone's serial, type, status, position, height, speed and
  heading, the pilot's position and the distance between them. New pure
  component `remoteid`, with 62 host checks. Not yet seen from a real drone.
- `-DFNC_DEMO_DRONE` build flag: a made-up drone for looking at the DRONE
  page on the bench.

### Explain what you see, milestone 2 (2026-12-08)

Added
- A detail screen for any row in ALERT or SNIFF, with two pages. INFO:
  what the thing is, why it got its label (the matching rule and how sure),
  signal, time in range, address. PACKET: the Bluetooth advert split into
  labelled fields, or what the Wi-Fi scan reports, with the matched part
  in yellow.
- An `about` sentence on every signature, compiled into the firmware.
- `classifier_describe()`: the rule behind a match, as text.

Changed
- In ALERT / SNIFF, holding the right button now opens the selected device
  instead of ignoring it; ignore is on the detail screen (tap right).
  Long-pressing a row on the touch screen still ignores it.

### Detector review, milestone 1 (2026-12-08)

Fixed
- Wi-Fi: the whole scan is classified (up to 96 access points), not only
  the 32 strongest, so a weak, distant camera is no longer dropped unseen.
  Recognised access points are always kept in the results table.
- Bluetooth: every advert is classified and a device is relabelled when its
  adverts change (for example a SmartTag that leaves its owner). Before, a
  device kept the first category it matched.

Added
- `docs/roadmap.md` (eight milestones, what the S3 can do, what needs other
  hardware) and `docs/detector-review.md` (comparison with SquachWatch-CYD).
- A documentation site (`mkdocs.yml`, `docs/`) and a browser sprite editor
  (`tools/art/editor.py`).

### Fish character (in progress)

Added
- A second home-screen character: a pixel goldfish in a bowl (water,
  sand, swaying weed, rising bubbles). It swims when calm, hovers with a
  `?`, darts with a `!`, and can be petted. Choose it with the new
  **Character** setting; the cat stays the default.
- `display_blit_sprite_flip()` to mirror a sprite left-to-right.

### Redesign: cat home screen, touch-first (2026-11-07)

**Breaking:** the menu and its nine modes are gone. The firmware is now four
screens: HOME, SNIFF, ALERT and SETTINGS.

Added
- HOME is the night-market cat; it stops with a `?` or trembles with a `!`
  when something new is detected.
- A HOME | SNIFF | ALERT | SET bar on every screen, tappable on the S3;
  lists and settings work by touch (tap to select, long-press to ignore).
- Scanning runs in the background on every screen.
- Screen timeout (30 s / 1 min / 5 min / never); the waking press does
  nothing else, and a new alert wakes the screen.
- ALERT shows what triggered each row, `now` for fresh sightings, and
  explains why it's quiet when empty.
- Home status line counts nearby trackers and Apple Find My devices
  ("all quiet, 1 tag, 4 Apple").
- SNIFF uses the same big rows as ALERT; unmatched devices get a BT / WiFi
  icon and label.
- Tap the cat to pet it (a heart pops up).

Changed
- ALERT lists only what is raising an alert right now, and its count
  matches the badge.
- "Mine" (trackers only) became **ignore**, for any device: hold a row in
  ALERT or SNIFF. "Forget my tags" became "Forget ignored".
- Separated tags (AirTag, SmartTag, Google, DULT) are `info`; they alert
  when the Following detector says one has stayed with you.

Removed
- The menu, Wi-Fi Scan, BLE Scan, ESP-NOW Remote (and its component),
  Fish Mode, Kawaii Face, Tracker Watch, the Detector mode (split into
  ALERT and SNIFF), the "Start in Detector" setting, and the fish / face
  sprites.

Fixed
- One-poll phantom touches from the CST816S are ignored.
- Each screen clears the frame before drawing.

### Settings and behaviour alerts (2026-11-07)

Added
- Behaviour detectors, host-tested with simulated time: **Following** (a
  tracker with you for 20+ minutes), **BLE spam** (Flipper-style popup
  bursts) and **Evil twin** (one Wi-Fi name open and secured, or from two
  vendors).
- Persistent settings in NVS; screen orientation is a runtime setting
  (`BOARD_UPSIDE_DOWN` is only the default).
- Drone Wi-Fi Remote ID toggle behind a legal notice. It is stored but
  does nothing yet.

### Signature catalogue (2026-11-07)

Added
- 38 signatures checked against primary sources, each with sources and
  caveats: trackers and their "away" states, DULT, drone Remote ID over
  BLE, camera glasses, GoPro, dashcams, Flock, Axon, police body cams,
  fleet routers, Hikvision, Dahua, EZVIZ, Tapo, Reolink, Wyze, Ring, Nest,
  Flipper Zero, WiFi Pineapple, BLE serial modules, Tesla.
- Signature compiler: match priority, per-rule confidence, `all_of`,
  `service_data_prefix`, BLE `name_regex`.
- 8×8 category icons; the signature compiler fails if an icon is missing.
- Host tests for the classifier (62 cases), run in CI.

Fixed
- BLE OUI rules compared the wrong end of the address.
- False positives: `FD5A` moved from AirTag to SmartTag, AirTag split from
  generic Apple Find My, Google UUID corrected, Ring / Nest lowered to
  `warn`; unsourced Flock and Nest SSIDs dropped.

### Two boards, one repo (2026-11-07)

Added
- T-Display S3 support next to the T-Display v1.1: build envs `tdisplay`
  and `tdisplay_s3`, SPI and i80 display backends, CST816S touch, layouts
  derived from the panel size.
- night-market's art pipeline, cat sprites and Detector (HITS / SNIFF)
  ported in; night-market is retired.
- Wi-Fi last-seen times, a log line per match, recycling of a full BLE
  table.
- First signature classifier, with AirTag, Tile and Flock.

Changed
- The display is rotated 180° by default.

Fixed
- Settle-based button debounce: no more double taps.

### Scaffold (2026-10-31 to 2026-11-01)

Added
- Firmware scaffold for the T-Display v1.1 with Wi-Fi scan, BLE scan and
  ESP-NOW, plus the CI and security pipeline (pre-commit, CodeQL, Semgrep,
  gitleaks, SBOM).
- Sprite engine, Fish Mode and Kawaii Face Mode.
- The plan for the surveillance / tracker detector.

Changed
- Platform pinned to pioarduino/platform-espressif32 55.03.312-1
  (ESP-IDF 5.5).
- Tuned for the real hardware: panel offset, menu scale, GPIO 35 pull-up.

Fixed
- ESP-IDF 5.x build and link errors (ESP-NOW callback, NimBLE security
  manager, IRAM size, GPIO driver dependency).
