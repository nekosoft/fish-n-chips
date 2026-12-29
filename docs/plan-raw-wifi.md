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
- The `promisc_rid` setting and its legal notice (TDDDG §5) exist but are
  hidden behind `-DFNC_DRONE_WIFI_RID`, and the notice says "Not active yet".
- The firmware is strictly passive (no deauth, jamming or spam, ever). This
  plan keeps that: capture is receive-only.

## How it works

1. **Capture.** Turn on promiscuous mode with the hardware filter set to
   management frames only (`WIFI_PROMIS_FILTER_MASK_MGMT`). Data frames,
   and so anything people actually send, are dropped by the radio before
   they reach our code.
2. **Hop.** The radio hears one channel at a time. A hopper task steps
   through channels 1 to 13 with `esp_wifi_set_channel`, roughly 250 ms a
   channel, so a full cycle takes about 3.3 s. A flood runs at tens to
   thousands of frames a second, so one stop on its channel is enough to
   see it.
3. **Parse, tiny.** The capture callback runs on the Wi-Fi driver's task,
   so it does almost nothing: read the frame-control byte, and for deauth
   (subtype `0xC`) and disassociation (`0xA`) copy the sender, receiver,
   BSSID, RSSI and channel into a small queue. No logging, no locks held,
   no allocation. Beacons (`0x8`) are handled the same way (see step 5).
4. **Detect.** A new behaviour detector, `DEAUTH`, counts frames per BSSID
   over a short window, normalised to the time actually spent on that
   channel. It raises an alert when the rate is clearly not normal traffic
   (start at 10 frames a second against one network, or any burst sent to
   the broadcast address, then tune against real captures).
5. **Was it forged?** Attack tools send deauths that claim to come from
   the access point. Compare the deauth frames' RSSI with the same BSSID's
   beacons: a difference of 15 dB or more marks the alert "probably
   forged", and the deauth RSSI says roughly how close the sender is. This
   is why beacons come through the capture path too.

### Sharing the radio

Two open questions, answered by the spike (step 1 below), decide the
design:

- **Can promiscuous capture and `esp_wifi_scan_start` run together?** If
  yes, keep the IDF scan for the access-point list and add capture beside
  it. If not, the hopper replaces the IDF scan while capture is on, and
  beacons parsed from captured frames fill the same `wifi_scan_entry_t`
  table (SSID, BSSID, RSSI, channel, security from the RSN / WPA
  elements). The rest of the firmware sees no difference.
- **What does it cost Bluetooth?** Wi-Fi and Bluetooth share one radio and
  time-slice it. Capture must not make the tracker detection worse:
  measure adverts heard a minute from a known AirTag with capture off and
  on, and tune the dwell time and coexistence settings until the drop is
  small.

## What the person sees

- **ALERT**: a red row, e.g. `DEAUTH office-wifi`. It counts towards the
  bell and the home character's `!` like any serious alert, and wakes the
  screen.
- **SNIFF**: the same row with the network-name rows, and it shows under
  the *Only Wi-Fi* filter.
- **DETAIL**: network name, channel, frames a second, broadcast or aimed at
  clients, "probably forged" with the signal difference, and a line on what
  it means: someone is disconnecting devices from this network; WPA3 or
  protected management frames make devices ignore it.
- **Ignore**: holding the row ignores the network name, as evil-twin rows
  already do (`settings_ssid_toggle`), for a network that deauths its own
  clients a lot.

## Privacy and legal

- **Off by default**, behind one setting with the existing notice. Rename
  *Drone WiFi RID* to **Raw Wi-Fi capture** (keep the NVS key
  `promisc_rid`, so nothing migrates), unhide it, and reword the notice: it
  listens to Wi-Fi management frames nearby, which is restricted in some
  places (Germany, TDDDG §5), so only enable it where it's legal.
- **Headers only.** Only management frames reach our code, and only the
  addresses, RSSI and channel are kept. No payloads.
- **Client addresses stay out.** Counts are kept per BSSID. A deauth's
  receiver address is used only to tell broadcast from aimed, then dropped.
  Nothing is written to flash.

## Steps

Each step is a PR, and the firmware works after every one.

1. **Spike: capture works at all.** Behind a build flag, turn on
   promiscuous capture, hop, and log counts of beacons, deauths and
   disassocs a channel over serial. Answer the two radio-sharing questions
   above. Trigger a real, legal deauth with the router's "disconnect this
   device" button and see it logged. Write down the answers here.
2. **Frame parser** (`components/wifi_frames`, pure C): frame control,
   addresses, beacon SSID and security. Host tests with frames built byte
   by byte, plus a few from a public capture.
3. **Capture and hopper** in `wifi_scan`, behind the setting, with the
   queue between the callback and a normal task. If step 1 said so, the
   beacon path feeds the access-point table.
4. **`DEAUTH` detector** in `components/behaviour`: per-BSSID counts,
   time-on-channel normalisation, forged check, hold time like the evil
   twin's (`BEH_TWIN_HOLD_MS`). Host tests with simulated time: a flood
   alerts, a router kicking one client doesn't, roaming doesn't, a forged
   flood is marked.
5. **UI**: ALERT and SNIFF rows, DETAIL page, the renamed setting and
   notice. Docs: features, limits (it can't name the attacker or see
   5 GHz), detector review.
6. **Tune on the device**: thresholds, dwell, Bluetooth cost, battery
   (capture keeps the receiver on more than the passive scan does).

Then, on the same capture path and each its own PR: Pwnagotchi and
ESP-deauther beacons, Wi-Fi Remote ID (`FA:0B:BC` beacons and NAN, the
French beacon), and probe-request counting (a number, no addresses).

## Testing a real flood

The roadmap's done-when is "a deauth attack from a test device raises an
alert". Sending deauth frames is restricted in many countries even
against your own network, and ESP-IDF refuses to transmit them from an
ESP32. In order of preference:

1. **Host tests** with frames from public research captures. No radio.
2. **The router's own disconnect button**: one real, legal deauth, to
   check capture and parsing on the air. Not a flood.
3. **A real flood** only where it's legal: your own access point and
   client, in a shielded box or with a lawful test setup, from a laptop
   with an injection-capable adapter. Check the local rules first.

## Decisions for later

- **Severity**: red alert (the default above) or amber warning, since it
  targets a network rather than you.
- **Thresholds**: the starting numbers above are guesses until step 6.
- **Channels**: 1 to 13 suits Europe. Elsewhere 12 and 13 may not be
  allowed to transmit on, but listening on them is fine.

## Done when

- With *Raw Wi-Fi capture* on, a flood against a nearby network raises a
  `DEAUTH` alert within a few seconds, and normal deauths (a client
  leaving, roaming) don't.
- With it off, the board behaves exactly as today.
- Bluetooth tracker detection is not noticeably worse with it on.
- The board still transmits nothing.
