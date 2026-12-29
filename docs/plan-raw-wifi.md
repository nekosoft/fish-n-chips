# Plan: raw Wi-Fi and deauth detection

Roadmap [milestone 4](roadmap.md#4-raw-wi-fi). Written 29 December 2026.

The goal is a passive deauthentication-flood alert: the board notices when
someone is knocking devices off a nearby network, and still transmits
nothing. Once frame capture works, the rest of milestone 4 (Wi-Fi Remote
ID, Pwnagotchi and deauther beacons, probe-request counting) builds on it.

## Where things stand

- `components/wifi_scan` runs the ESP-IDF passive scan
  (`esp_wifi_scan_start`, `WIFI_SCAN_TYPE_PASSIVE`) every 4 s
  (`SCANNER_WIFI_PERIOD_MS`). It only ever gets the access-point list built
  from beacons. Deauth frames never reach our code.
- `components/behaviour` already has the shape this needs: pure logic,
  callers pass the time, host-tested with `-DBEHAVIOUR_HOST_TEST`, alerts
  as `beh_alert_t` that the UI lists in ALERT and SNIFF.
- The `promisc_rid` setting exists but is hidden behind
  `-DFNC_DRONE_WIFI_RID`. This plan replaces it with *Deauth watch*.
- The **Radios** setting turns Wi-Fi and Bluetooth listening on or off
  (off to start).
- The firmware is strictly passive (no deauth, jamming or spam, ever). This
  plan keeps that: capture is receive-only.
- This is research: privacy and legal limits aren't a design constraint
  here. Anyone who needs them can change the code.

## How it works

1. **Capture.** Turn on promiscuous mode with the hardware filter set to
   management frames only (`WIFI_PROMIS_FILTER_MASK_MGMT`). Data frames,
   and so anything people actually send, are dropped by the radio before
   they reach our code.
2. **Hop.** The radio hears one channel at a time, so it steps through
   channels 1 to 13. How long it stays on each, and how much radio time
   Wi-Fi gets against Bluetooth, is what *Deauth watch* changes (below). A
   flood runs at tens to thousands of frames a second, so one stop on its
   channel is enough to see it.
3. **Parse, tiny.** The capture callback runs on the Wi-Fi driver's task,
   so it does almost nothing: read the frame-control byte, and for deauth
   (subtype `0xC`) and disassociation (`0xA`) copy the sender, receiver,
   BSSID, RSSI and channel into a small queue. No logging, no locks held,
   no allocation. Beacons (`0x8`) are handled the same way (see step 5).
4. **Detect.** A new behaviour detector, `DEAUTH`, counts frames per BSSID
   and per client over a short window, normalised to the time actually
   spent on that channel. It raises an alert when the rate is clearly not
   normal traffic (start at 10 frames a second against one network, or any
   burst sent to the broadcast address, then tune against real captures).
5. **Was it forged?** Attack tools send deauths that claim to come from
   the access point. Compare the deauth frames' RSSI with the same BSSID's
   beacons: a difference of 15 dB or more marks the alert "probably
   forged", and the deauth RSSI says roughly how close the sender is. This
   is why beacons come through the capture path too.

### Sharing the radio

Two open questions, answered by the spike (step 1 below), decide the
design:

- **Can promiscuous capture and `esp_wifi_scan_start` run together?** If
  yes, normal scanning gets deauth detection nearly free: capture listens
  while the IDF scan sweeps the channels it already sweeps. If not, our
  own hopper replaces the IDF scan, and beacons parsed from captured frames
  fill the same `wifi_scan_entry_t` table (SSID, BSSID, RSSI, channel,
  security from the RSN / WPA elements), with the same radio time the IDF
  scan has today unless *Deauth watch* is on. The rest of the firmware sees no
  difference.
- **What does it cost Bluetooth?** Wi-Fi and Bluetooth share one radio and
  time-slice it. Normal scanning must not make tracker detection worse:
  measure adverts heard a minute from a known AirTag today, with capture
  in normal scanning, and with Deauth watch on. Normal scanning should
  match today; Deauth watch's drop is written down so the setting can say
  what it costs.

## What the person sees

- **ALERT**: a red row, e.g. `DEAUTH office-wifi`. It counts towards the
  bell and the home character's `!` like any serious alert, and wakes the
  screen.
- **SNIFF**: the same row with the network-name rows, and it shows under
  the *Only Wi-Fi* filter.
- **DETAIL**: network name, channel, frames a second, broadcast or aimed at
  clients, which clients are being hit (addresses and vendor) and how
  often, "probably forged" with the signal difference, and a line on what
  it means: someone is disconnecting devices from this network; WPA3 or
  protected management frames make devices ignore it.
- **Ignore**: holding the row ignores the network name, as evil-twin rows
  already do (`settings_ssid_toggle`), for a network that deauths its own
  clients a lot.

## Normal scanning and Deauth watch

Deauth detection is part of normal scanning: whenever **Radios** is on,
it runs at best effort, with nothing to turn on. For people who want to
detect deauths specifically, a new **Deauth watch** setting (on / off,
off by default) gives it more radio time. It replaces the hidden *Drone
WiFi RID* row (a new NVS key; the old `promisc_rid` is dropped).

| | Wi-Fi time | Deauth detection | Cost |
|---|---|---|---|
| **Radios on** (normal scanning) | the same as today | Best effort: capture runs on the time the Wi-Fi scan already has. Catches a flood that lasts a sweep or two (about 10 s); can miss a short burst. | none: Bluetooth and battery as today |
| **+ Deauth watch on** | more | Shorter cycle, longer stops on channels with access points, alerts sooner. | Bluetooth hears trackers less often; more battery |

With **Radios** off, nothing listens, as today.

The numbers behind both (dwell per channel, cycle length, the
coexistence preference, the alert threshold) live as constants next to
the detector's other `BEH_` constants, so anyone who wants a different
balance can change them in one place.

## Steps

Each step is a PR, and the firmware works after every one.

1. **Spike: capture works at all.** Behind a build flag, turn on
   promiscuous capture, hop, and log counts of beacons, deauths and
   disassocs a channel over serial. Answer the two radio-sharing questions
   above. Trigger a real deauth with the router's "disconnect this
   device" button and see it logged. Write down the answers here.
2. **Frame parser** (`components/wifi_frames`, pure C): frame control,
   addresses, beacon SSID and security. Host tests with frames built byte
   by byte, plus a few from a public capture.
3. **Capture and hopper** in `wifi_scan`, part of normal scanning, with the
   queue between the callback and a normal task. If step 1 said so, the
   beacon path feeds the access-point table.
4. **`DEAUTH` detector** in `components/behaviour`: per-BSSID and
   per-client counts, time-on-channel normalisation, forged check, hold
   time like the evil twin's (`BEH_TWIN_HOLD_MS`). Host tests with simulated time: a flood
   alerts, a router kicking one client doesn't, roaming doesn't, a forged
   flood is marked.
5. **Deauth watch**: the setting, and the hopper and coexistence changes
   it switches on.
6. **UI**: ALERT and SNIFF rows, DETAIL page. Docs: features (Deauth
   watch and what it costs), limits (it can't name the attacker or see
   5 GHz; normal scanning can miss short bursts), detector review.
7. **Tune on the device**: thresholds and dwell, with and without Deauth
   watch; Bluetooth cost; battery.

Then, on the same capture path and each its own PR: Pwnagotchi and
ESP-deauther beacons, Wi-Fi Remote ID (`FA:0B:BC` beacons and NAN, the
French beacon), and probe requests (which devices are looking for which
networks).

## Testing a real flood

The roadmap's done-when is "a deauth attack from a test device raises an
alert". ESP-IDF refuses to transmit deauth frames from an ESP32, so the
flood comes from elsewhere:

1. **Host tests** with frames from public research captures. No radio.
2. **The router's own disconnect button**: one real deauth, to check
   capture and parsing on the air.
3. **A real flood** against your own access point and client, from a
   laptop with an injection-capable adapter (`aireplay-ng`, `mdk4`).

## Decisions for later

- **Severity**: red alert (the default above) or amber warning, since it
  targets a network rather than you.
- **Thresholds**: the starting numbers above are guesses until step 7.
- **Turning it off**: only if step 1 shows deauth detection in normal
  scanning costs Bluetooth or battery something after all.
- **Channels**: 1 to 13 suits Europe. Elsewhere 12 and 13 may not be
  allowed to transmit on, but listening on them is fine.

## Done when

- With **Radios** on, a flood that lasts 10 s against a nearby network
  raises a `DEAUTH` alert, and Bluetooth tracker detection and battery
  life are as today.
- With **Deauth watch** on too, a flood raises the alert within a few
  seconds.
- Either way, normal deauths (a client leaving, roaming) don't alert.
- The board still transmits nothing.
