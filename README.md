<h1 align="center"><img src="docs/img/banner.svg" width="960" alt="fish-n-chips: passive tracker and surveillance detector"></h1>

<div align="center">

**[Project site](https://ludahex.nl/projects/fish_chips_workshop/)** ·
**[Flash it from your browser](https://ludahex.nl/projects/fish_chips_workshop/flash/)** ·
[How to use it](https://ludahex.nl/projects/fish_chips_workshop/guide/) ·
[Download](https://github.com/nekosoft/fish-n-chips/releases/latest)

[What's on screen](#whats-on-screen) ·
[Controls](#controls) ·
[What it can't see](#what-it-cant-see) ·
[Signatures](signatures/README.md) ·
[Build, flash, test](#build-flash-test) ·
[Changelog](CHANGELOG.md) ·
[Docs](docs/index.md)

3D-printed cases:
[T-Display S3 Touch](cases/t-display-s3-touch/) ·
[T-Display S3 1.9″](cases/t-display-s3-1.9in/) ·
[Named](cases/named/)

</div>

A pocket surveillance and tracker detector for two LilyGo boards:

| Board | Chip | Screen | Build env |
|---|---|---|---|
| **T-Display v1.1** | ESP32 | 1.14″ 240×135, two buttons | `tdisplay` |
| **T-Display S3** | ESP32-S3 | 1.9″ 320×170, two buttons + optional touch | `tdisplay_s3` |

It listens passively to Bluetooth LE and 2.4 GHz Wi-Fi and recognises
trackers, cameras, body cams, drones and attack tools from a catalogue of
public identifiers (Bluetooth SIG numbers, IEEE OUIs, vendor docs). Both
scans are passive: it sends nothing over the air, so it can't be followed
by its own radio. The radios start off: turn them on in SETTINGS.

<!-- --8<-- [start:screen] -->
## What's on screen

**Home is a fish** in its bowl (or a cat wandering a night market: set
*Character* in SETTINGS). Either one reacts to what's **new**:

| Pet | Meaning |
|---|---|
| swimming (or walking) | nothing new |
| stops, yellow `?` (10 s) | something noteworthy just appeared (e.g. a Tile, a GoPro, a tag away from its owner) |
| stops, yellow `?` (30 s) | a new **medium** alert: something that might be recording you but is ordinary (a doorbell or home camera, a Flipper, a drone) |
| trembling, red `!` (30 s) | a new **high** alert (Flock, Axon, a body cam…), or a behaviour alert is active (e.g. a tracker following you) |

In the bowl, the fish hovers with a `?` and darts back and forth with a
`!`. An old ship's lantern standing in the sand, with weed wrapped round
it, stays dark until something raises an alert; then its red light
flashes on and off (for a medium alert it glows a solid amber). The cat
stops and trembles instead. Everything else works the same.

The top bar adds context, e.g. **all quiet, 1 tag, 4 Apple**: trackers
(AirTags, SmartTags, Tiles…) and other Apple Find My devices (mostly iPhones
and AirPods near their owners) heard in the last minute. Being nearby doesn't
make them an alert; they're listed in SNIFF.

Every screen has the same column of icons down the right-hand edge, top to
bottom: **SNIFF** (a magnifier), **ALERT** (a bell), **SET** (a gear) and
**FEED** (a heart), with a white frame round the one you're on. FEED drops
a pinch of food into the fish's bowl and the fish goes after it; the cat
gets treats on the street (a fish, a donut) and trots over to munch them. The bell turns red (high) or amber (only
medium) while something is raising an alert; ALERT's status line gives the
number. Hold the bottom button to get back HOME
from anywhere.

- **ALERT**: exactly what's raising the alert, nothing else: behaviour
  alerts (red rows), then warn/alert matches heard in the last minute. The
  number is the same as the badge. Something that stays nearby stays here;
  once it hasn't been heard for a minute it drops off. Each row: icon,
  label, signal strength (dBm), and when it was last heard (`now`, `12s`,
  `3m` ago). `?` after a label = matched by a broad, low-confidence rule.
- **SNIFF**: everything both radios can see, in sections headed by a
  divider line: **MATCHED (n)** (devices a signature recognised, and
  network-name rows), then **OTHERS (n)** (everything else), then
  **IGNORED (n)** if you've ignored any. A section with nothing in it has
  no divider. The row at the top changes the order: strongest or weakest
  signal first, A-Z, Z-A, or only Wi-Fi or only Bluetooth. The sections
  stay in the same order whatever the order. SNIFF opens with that row
  selected: hold top (or tap it) for the next order, or tap bottom to step
  down to the first device. It's back to strongest first after power-off.
  Coming back from a device's detail screen puts you back on that device.
- **SETTINGS**: screen timeout, character (cat or fish), start surveillance
  mode, **Take the tour >** (a two-minute guided demo of the buttons, the
  screens and what the alerts mean, ending with feeding your fish or cat),
  **Radios** (off, on, Wi-Fi only or BT only; off to start: see below),
  **Deauth (exp)** (experimental deauth-flood detection, off to start; see
  below), and **Ignored (n) >**:
  a list of everything you've told it to ignore (network names, then
  devices, named by what they were), to stop ignoring one at a time or
  clear them all, in case something was ignored by accident. Last,
  **About >** shows the firmware's name, version and author.

**Surveillance mode** is for leaving it running on the battery all day.
Start it from SETTINGS. The screen goes dim: a bobber floats on a night-time
pond, with how long the line has been in, what's been caught and the
battery. When something new raises an alert it's a **catch**: the screen
lights up for 30 seconds with the fish on the hook, what it is and a line
about it (a camera, smart glasses, a body cam, a tag that's following you…).
Something worth knowing but not alarming, like a Tile walking past, is a
**nibble**: the bobber twitches and names it, and the screen stays dim. The
run is saved every 10 minutes, so after the battery dies the next start
shows how long it lasted. Surveillance mode carries on after a restart.

**The radios start off.** A new (or erased) board is a pet only: Wi-Fi
and Bluetooth are never started, nothing is detected, the top bar says
*radios off* and ALERT and SNIFF say so too. To start detecting, set
**Radios** in SETTINGS (hold top to step through the values); it takes
effect at once, no restart, and is remembered:

- **off**: neither radio listens; the battery lasts much longer.
- **on**: Wi-Fi and Bluetooth, everything it can detect.
- **Wi-Fi only**: Bluetooth is off, so trackers (and *following*)
  aren't detected.
- **BT only**: Wi-Fi is off, so Wi-Fi cameras and
  networks aren't detected.

With one radio off, ALERT and SNIFF say which along the bottom, and the
home screen's top bar says so while all is quiet. What the radio that went
off had heard is cleared.

**What is this?** Open any row in ALERT or SNIFF (tap it again once it is
selected, or hold the top button) for a detail screen with two pages:

- **INFO**: what the thing is in one sentence, why it got that label (the
  rule that matched, and how sure that makes us), signal strength, how long
  it has been in range, and its address.
- **PACKET**: what it actually broadcast. For Bluetooth, the advert split
  into its fields, one per line; for Wi-Fi, what the scan reports. The part
  the signature matched is in yellow.
- **DRONE** (only for a drone sending Remote ID over Bluetooth): what the
  drone says about itself: serial number, position, height, speed and
  heading, and where its pilot is, with the distance between the two. It
  is self-reported and not verified.

**Ignore** a device from its detail screen (hold top, then confirm), or by long-pressing its
row: your own tags, your car, a neighbour's doorbell camera. It never raises
an alert again (and a tracker you ignore is never reported as following
you); in SNIFF it gets a grey bar. Do the same again to stop ignoring it.

Behaviour alerts:
- **Following**: the same tracker with you for 20+ minutes. There's no GPS,
  so a tag parked next to you while you sit still also qualifies; ignore
  your own tags and they're never reported.
- **BLE spam**: a burst of fake pairing popups from many new addresses close by
  (Flipper-style). Earbuds in everyday use don't count, so a crowd stays quiet.
- **Evil twin**: one Wi-Fi name served both open and secured. A name served
  by radios from different makers (how big office and venue networks look)
  is listed in SNIFF as information and doesn't raise an alert. Open a twin
  to see its access points grouped by maker; hold top on it to ignore that
  network name.
- **Deauth** (experimental, off unless you turn it on): someone is
  flooding a Wi-Fi network with deauthentication
  frames, which knocks its devices off (a common first step before an evil
  twin or a password grab). A red `DEAUTH <network>` row. Open it for the
  channel, frames a second, whether the frames go to everyone or at
  particular devices (with their addresses, and maker where a signature
  knows it), and "probably forged" when the frames that claim to come from
  the router are 15 dB or more louder or quieter than its own beacons. It
  can't say who sends them. WPA3, or protected management frames, make
  devices ignore them. Hold top on it to ignore that network name, for a
  network that kicks its own devices a lot.

  **Deauth (exp)** in SETTINGS turns it on. It is experimental: it hasn't
  been tested against real attacks, so it can miss a flood or alert on a
  busy network. The first time you turn it on it shows a short notice;
  hold top again to confirm.
  - **off** (the default): no deauth detection. The board doesn't listen
    to Wi-Fi management frames at all.
  - **on**, with **Radios** on: it listens to Wi-Fi management frames
    (receive only) while it scans, and catches a flood that lasts a sweep
    or two (about 10 s). Bluetooth and battery as usual.
  - **on**, with **Radios** on *Wi-Fi only* (where it works best): with no
    Bluetooth to share the radio, between scans it also steps through
    channels 1 to 13 itself, staying longer where there are networks, so
    it notices sooner and catches shorter bursts.
  - With Radios on *BT only* or off, it hears nothing.

**Wi-Fi news** (information only, in SNIFF; you decide whether it matters):
- **New AP**: an access point turns up for a network name whose others have
  been around for 5 minutes. Usually a reboot or a hotspot; sometimes a twin
  switched on nearby. Worth a look if it's much louder than the rest.
- **Clone**: one address heard twice at once, on another channel or with
  other security. Real hardware doesn't do that.

<!-- --8<-- [end:screen] -->

<!-- --8<-- [start:controls] -->
## Controls

**Touch (S3):** tap an icon on the right to go there; tap the fish (or cat) to pet it (a heart pops up). In ALERT / SNIFF, tap a row to
select it (tapping near the top or bottom scrolls), tap it again to open its
detail screen, or long-press it to ignore that device. On the detail screen,
tap PACKET / INFO, IGNORE or BACK. In Settings, tap a row to change it.

**Buttons (both boards):**

The two buttons sit one above the other at the end of the board. One rule
everywhere: **top = up, bottom = down; hold top = open or select, hold
bottom = back out** one level.

| Where | Tap bottom | Tap top | Hold bottom | Hold top |
|---|---|---|---|---|
| Home | highlight down | highlight up | screen off | open the highlighted icon (with no alerts, the bell says so instead) |
| ALERT / SNIFF | scroll down (skips SNIFF's dividers) | scroll up | home | open the selected device (SNIFF opens on its top row: hold top there for the next order) |
| Detail | next page | previous page | back to the list | ask to ignore / unignore it |
| Ignore prompt | — | — | no | yes |
| Settings | row down | row up | home | change the row |
| Surveillance | peek / put a catch away | peek / put a catch away | reel in (home) | — |

On the touch screen, surveillance mode is tap to peek or put a catch away,
long-press to reel in.

The screen turns off after the timeout; any press wakes it (without acting),
and so does a new alert. In surveillance mode it stays dim instead.

<!-- --8<-- [end:controls] -->

<!-- --8<-- [start:limits] -->
## What it can't see

No hit is not an all-clear:

- **Classic Bluetooth** devices, which includes most documented card skimmers (HC-05/HC-06).
- **5 GHz- and 6 GHz-only Wi-Fi**: both boards are Wi-Fi 4 (802.11 b/g/n), 2.4 GHz only. Newer routers and cameras are heard when they also use 2.4 GHz, as most do. Nor Wi-Fi **clients**: the Wi-Fi scan sees access points.
- **Passive** sensors: Wi-Fi/BLE trackers that only listen, and wired or cellular cameras and ANPR.
- **IMSI catchers, TETRA, sub-GHz**: different radios entirely.
- **BLE 5 extended advertising and long-range mode** on the T-Display v1.1: its Bluetooth 4.2 radio can't receive them. The S3 can. Some drones only send Remote ID this way.

<!-- --8<-- [end:limits] -->

<!-- --8<-- [start:build] -->
## Build, flash, test

PlatformIO with ESP-IDF 5.5 (pinned in `platformio.ini`):

```sh
pio run                              # build both boards
pio run -e tdisplay_s3 -t upload     # flash the S3 (native USB, /dev/cu.usbmodem*)
pio run -e tdisplay    -t upload     # flash the v1.1 (CH9102, /dev/cu.wchusbserial*)
pio device monitor                   # serial @ 115200
tests/host/run.sh                    # classifier + detector tests on the host, no board needed
```

**Just want to flash a board?** Each [release](https://github.com/nekosoft/fish-n-chips/releases)
has a ready-made image per board, which flashes from a browser with no
toolchain; the release notes say how. The T-Display v1.1 is on
[v0.1.5](https://github.com/nekosoft/fish-n-chips/releases/tag/v0.1.5) for
now: later releases haven't been tested on one yet.

**Flashing a board for someone else?** Erase it first. Uploading replaces
the program but keeps the board's settings storage, so a used board would
hand its next owner the old character, ignore list and surveillance run
record. A board coming back from a workshop, or going out to one, gets:

```sh
pio run -e tdisplay_s3 -t erase      # wipe the whole flash, settings included
pio run -e tdisplay_s3 -t upload     # then flash as usual
```

The splash and SETTINGS show the version from `git describe`: `v0.1.0`
on a tag, `v0.1.0-3-gabc1234` between releases, with `-dirty` for
uncommitted changes. A pre-build script reconfigures whenever that
changes, so the label always matches what you flash.

To release, tag `main` and push the tag (`git tag -a v0.2.0 -m ... &&
git push origin v0.2.0`). The Release images workflow builds both boards
from a fresh checkout and attaches the images of the boards in its
`RELEASE_BOARDS` (for now the S3 only) to the GitHub release; it refuses
images that don't say the tag's version.

<!-- --8<-- [end:build] -->

## Signatures

Every signature, the devices it matches and the identifiers it uses are
listed in [`signatures/README.md`](signatures/README.md).

One JSON file per category in `signatures/`, compiled to C by
`tools/sigs/compile.py` (schema in `tools/sigs/schema.md`), which also
rewrites that list. Every signature lists its sources and caveats. Icons
are 8×8 sprites in `art/icon_*.json` (`tools/art/compile.py`; previews in
`build/art-preview/`).

Design notes, research findings and the roadmap: `docs/plan-surveillance-detector.md`.
What changed and when: `CHANGELOG.md`.

## Credits

Made by Yianna Paris, aka punk_fairybread.

Inspired by [SquachWatch-CYD](https://github.com/skizzophrenic/SquachWatch-CYD)
(architecture only: no code copied). Identifier research draws on the
Bluetooth SIG and IEEE registries, Google's FMDN spec, the IETF DULT draft,
opendroneid, SEEMOO's AirGuard / OpenHaystack research, and community
projects such as DeFlock, flock-you and Wall-of-Flippers (facts only).

## Licence

Copyright (C) 2026 Yianna Paris (punk_fairybread).

fish-n-chips is free software: you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the Free
Software Foundation, either version 3 of the License, or (at your option)
any later version. It is distributed in the hope that it will be useful,
but without any warranty; see [LICENSE](LICENSE) for the full terms.

In short: take it, read it, change it, flash it, share it. If you hand out
or sell boards running a changed version, share your changes under the same
licence.

Third-party parts keep their own terms: the 5x7 screen font in
`components/display/font6x8.h` is the classic GLCD font as used in Adafruit
GFX (BSD licence), and ESP-IDF and NimBLE are under the Apache 2.0 licence.
