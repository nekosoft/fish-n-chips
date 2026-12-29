# Detector review, December 2026

A record of the review done on 8 December 2026: how fish-n-chips'
detectors compare with
[SquachWatch-CYD](https://github.com/skizzophrenic/SquachWatch-CYD), where
ours fall short of what the ESP32-S3 can do, and what would make the device
teach more. The plan that came out of it is the [roadmap](roadmap.md).

!!! note "Basis"
    SquachWatch was compared from its README as of 6 December 2026: the
    detection table and the first part of the usage section, not the whole
    file and not its source. SquachWatch is GPL-3.0; only public facts
    about what it detects are used here.

## Summary

fish-n-chips matches SquachWatch on trackers and consumer cameras and goes
further on tracker behaviour. It is behind on anything that needs raw Wi-Fi
frames, on drones, and on helping the user understand what they are
looking at.

## Detector by detector

| SquachWatch type | fish-n-chips | Gap |
|---|---|---|
| AirTag, SmartTag, Google tag, Tile | Yes, plus "away" states, DULT, Chipolo, Pebblebee | Ours is more detailed |
| Flock | Yes: Wi-Fi and the battery's BLE advert | They match 49 address prefixes, of which they say one is registered to Flock; we use only the registered one, on purpose |
| Axon | Yes | — |
| Camera glasses (Meta, Spectacles) | Yes | — |
| Ring | Yes | — |
| Generic and consumer cameras | Hikvision, Dahua, EZVIZ, Tapo, Reolink, Wyze, Nest; since 26 Dec also Axis, Bosch, Mobotix, Dallmeier, Hanwha, Verkada, Avigilon, Uniview | Tuya left out on purpose: its prefixes are in every smart plug |
| Plate readers (Motorola, Genetec) | Motorola; since 26 Dec also Genetec, plus Jenoptik, Sensys Gatso, Arvoo and Q-Free for Germany and the Netherlands | Vitronic only has sub-blocks a 24-bit rule can't match |
| Skimmers | BLE serial modules only | Same limit on the S3: no Classic Bluetooth |
| Hacker tools | Flipper Zero, WiFi Pineapple | Pwnagotchi and ESP deauthers missing |
| Evil twin | Yes | — |
| Drone Remote ID | Matched over legacy BLE only | No Wi-Fi Remote ID; no decoding of position, serial or operator location |
| Deauth floods | Since 29 Dec: experimental, off by default (a setting): from promiscuous capture of management frames, normalised to time on each channel, with a forged check against the network's beacons | Not yet tested against a real flood |
| Raven gunshot sensor | No | Our research found its identifiers are not in adverts; they match a range of service UUIDs. Needs a test |
| iBeacon | No | Easy; they ship it off by default |
| Smart speakers | No | Easy; they ship it off by default |
| User-defined Wi-Fi name alerts | No | Easy |
| LoRaWAN operators | No | Needs LoRa hardware |

In fish-n-chips and not in their table: the **Following** detector, **BLE
popup-spam** detection, GoPro, dashcams, Tesla, fleet routers and other
body-camera brands.

Around the detectors, SquachWatch also has a persistent log of about 1,800
sightings, a per-device signal view, an air-activity graph, confidence and
type filters, a browser emulator and a web flasher. fish-n-chips has none
of these yet.

## Weaknesses found in our detectors

| Finding | Effect | State |
|---|---|---|
| Wi-Fi results were capped at the 32 strongest access points before classification | In a dense area a weak, distant camera was dropped unseen | **Fixed**: up to 96 are classified, and recognised ones are kept first |
| A Bluetooth device kept its first classification | A SmartTag that went "away" stayed labelled as a normal one | **Fixed**: every advert is classified; see `classifier_should_relabel()` |
| Wi-Fi sees only the access-point list | No deauth floods, Wi-Fi Remote ID, Pwnagotchi or client devices | **Partly fixed**: with the experimental deauth setting on, management frames are captured and deauth floods detected; the rest is roadmap milestone 4 |
| Bluetooth listens passively to legacy adverts only | Names in scan responses are missed; BLE 5 extended adverts are missed, which is how many drones send Remote ID | Milestone 3 (extended adverts: enabled on the S3) |
| The Wi-Fi scan was active | The device sent probe requests with its fixed MAC, so it could be followed | **Fixed**: the scan is passive and the device sends nothing |
| Only three signatures have been seen on real devices | The rest are checked against documents only | Milestone 6 makes field-testing practical |
| Nothing is remembered | A walk can't be reviewed afterwards | Milestone 6 |

## Making it more educational

Ideas from the review, in the order they appear on the roadmap.

- **Explain each detection on the device.** *Built in milestone 2.* A
  detail screen shows what the thing is, how it was recognised and how
  sure we are.
- **Show the packet.** *Built in milestone 2.* The advert's fields, one
  per line, with the part the signature matched highlighted.
- **Show the band.** A channel view of 2.4 GHz: overlapping Wi-Fi channels
  and the three BLE advertising channels.
- **Signal finder.** A live meter for one device teaches how signal
  strength relates to distance, and why walls and bodies make it
  unreliable.
- **Live capture to a laptop.** Frames streamed over USB into Wireshark
  turn the device into a classroom sniffer.
- **A primer on this site.** How BLE advertising and Wi-Fi beacons work,
  why addresses rotate, what each tracker family broadcasts, each ending
  with something to try on the device.
- **Replay.** Recorded adverts played back, so people can learn without
  the real hardware nearby.
