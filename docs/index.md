# fish-n-chips

A pocket surveillance and tracker detector for two LilyGo boards. It listens
to Bluetooth LE and 2.4 GHz Wi-Fi and recognises trackers, cameras, body
cams, drones and attack tools from a catalogue of public identifiers.

| Board | Chip | Screen | Input | Build env |
|---|---|---|---|---|
| **T-Display v1.1** | ESP32 | 1.14″ 240×135 | two buttons | `tdisplay` |
| **T-Display S3** | ESP32-S3 | 1.9″ 320×170 | two buttons + optional touch | `tdisplay_s3` |

## Meet your new friend

Home is a fish in its bowl (or, if you prefer, a cat wandering a night
market). While nothing new is around, it swims. When something noteworthy
appears it hovers with a `?`; when something serious appears, or a tracker
has been following you, it darts back and forth with a `!` (the cat stops
and trembles instead).
Three more screens sit behind the icons on the right: **SNIFF** (everything in
range), **ALERT** (only what is raising an alert now) and **SET** (settings).

## Quick links

[Project site on ludahex.nl: flash it from your browser, how to use it →](https://ludahex.nl/projects/fish_chips_workshop/){ .md-button .md-button--primary }

<div class="grid cards" markdown>

- **[Features](features.md)**
- **[Limits](limits.md)**
- **[Architecture](architecture.md)**
- **[Developing](developing.md)**
- **[Hardware](hardware.md)**
- **[Signature catalogue](signatures/catalogue.md)**
- **[Build and flash](build.md)**
- **[Roadmap](roadmap.md)**
- **[Detector review](detector-review.md)**
- **[Research and history](plan-surveillance-detector.md)**
- **[Changelog](changelog.md)**

</div>

## Current state of the project

| Area | State |
|---|---|
| Two boards from one tree | Done. Only the S3 has been run on hardware since the split. |
| Signature catalogue | 51 signatures. Three have been seen against real devices; the rest are checked against documentation. |
| Behaviour alerts | Following, BLE spam and Evil twin are built and host-tested. |
| Drone Remote ID over Wi-Fi | Not built. The setting exists but does nothing yet. |
| Sighting log | Not built: nothing is logged, and sightings are gone at power-off. Planned, and off by default when it comes ([roadmap](roadmap.md#6-sighting-log)). |
| Releases | Published on GitHub with a ready-to-flash image for each board: see the [latest release](https://github.com/nekosoft/fish-n-chips/releases/latest). |

## Credits

Inspired by [SquachWatch-CYD](https://github.com/skizzophrenic/SquachWatch-CYD)
(architecture only: no code copied) and other fun projects like Pwnagotchi.
Identifier research started with my own research of various devices and also
references Bluetooth SIG and IEEE registries, Google's FMDN spec, the IETF DULT draft,
opendroneid, SEEMOO's AirGuard / OpenHaystack research, and community
projects such as DeFlock, flock-you and Wall-of-Flippers.
