# fish-n-chips

A pocket surveillance and tracker detector for two LilyGo boards. It listens
to Bluetooth LE and 2.4 GHz Wi-Fi and recognises trackers, cameras, body
cams, drones and attack tools from a catalogue of public identifiers.

| Board | Chip | Screen | Input | Build env |
|---|---|---|---|---|
| **T-Display v1.1** | ESP32 | 1.14″ 240×135 | two buttons | `tdisplay` |
| **T-Display S3** | ESP32-S3 | 1.9″ 320×170 | two buttons + optional touch | `tdisplay_s3` |

## The idea in one screen

Home is a fish in its bowl (or, if you prefer, a cat wandering a night
market). While nothing new is around, it swims. When something noteworthy
appears it hovers with a `?`; when something serious appears, or a tracker
has been following you, it darts back and forth with a `!` (the cat stops
and trembles instead).
Three more screens sit behind the icons on the right: **SNIFF** (everything in
range), **ALERT** (only what is raising an alert now) and **SET** (settings).

## Where to go

<div class="grid cards" markdown>

- **[Features](features.md)**

    The four screens, what the fish or cat means, behaviour alerts, ignoring devices,
    and the controls on each board.

- **[Limits](limits.md)**

    What it cannot see. No hit is not an all-clear.

- **[Architecture](architecture.md)**

    Components, tasks, how an advert becomes a row on screen, and the two
    code generators.

- **[Developing](developing.md)**

    Where things live in the code, recipes for extending it, and good
    places to help.

- **[Hardware](hardware.md)**

    The two boards, pins, memory and flash layout.

- **[Signature catalogue](signatures/catalogue.md)**

    Every device it recognises, how it is matched, with notes and sources.

- **[Build and flash](build.md)**

    PlatformIO commands, host tests, and previewing this site.

- **[Roadmap](roadmap.md)**

    Eight milestones, what the S3 can do, and what needs other hardware.

- **[Detector review](detector-review.md)**

    How the detectors compare with SquachWatch, and what was found lacking.

- **[Research and history](plan-surveillance-detector.md)**

    The original phase plan, the identifier research and the reasoning.

- **[Changelog](changelog.md)**

    What changed and when.

</div>

## State of the project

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
(architecture only: no code copied). Identifier research draws on the
Bluetooth SIG and IEEE registries, Google's FMDN spec, the IETF DULT draft,
opendroneid, SEEMOO's AirGuard / OpenHaystack research, and community
projects such as DeFlock, flock-you and Wall-of-Flippers (facts only).
