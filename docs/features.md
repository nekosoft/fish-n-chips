# Features

At a glance:

| Feature | What it does |
|---|---|
| Cat or fish home screen | Mood shows what's new nearby: calm, `?` or `!`. Choose the character in SETTINGS. |
| SNIFF | Everything both radios can see, under dividers: MATCHED (recognised devices and network-name rows), OTHERS, and IGNORED, each with a count. A row at the top sorts by signal (strongest or weakest first) or name (A-Z, Z-A), or shows only Wi-Fi or only Bluetooth; the sections stay in the same order. SNIFF opens on that row. Strongest first after power-off. |
| ALERT | Only what is raising an alert right now, with what triggered it. |
| Detail screen | For any device: what it is, why it was recognised, and the packet it sent. For a drone sending Bluetooth Remote ID: its serial, position, height and speed, and its pilot's position. |
| Behaviour alerts | Following (a tracker with you 20+ minutes), BLE spam, Evil twin, and (experimental, off by default) Deauth: someone knocking devices off a Wi-Fi network. |
| Ignore | Hold a row to silence your own tags or a neighbour's camera. |
| Settings | Screen timeout, character, start surveillance mode, take the tour, radios, experimental deauth detection, the ignored list. |
| Background scanning | Detection runs on every screen, and with the screen off. |
| Screen wake | A new alert turns the screen back on. |
| Two boards | Touch-first on the S3; the two buttons reach everything on both. |

Which devices it recognises is in the [catalogue](signatures/catalogue.md).
On the docs site, the README's screen and controls sections follow.

<!-- include "README.md:screen" -->
*What's on each screen is in the [README](../README.md#whats-on-screen).*
<!-- /include -->

<!-- include "README.md:controls" -->
*The controls are in the [README](../README.md#controls).*
<!-- /include -->

## Settings

| Row | Choices | Default | Notes |
|---|---|---|---|
| Screen timeout | 30 s / 1 min / 5 min / never | 1 min | Backlight only: scanning continues. |
| Character | fish / cat | fish | Who lives on the home screen. Takes effect immediately. |
| Start surveillance > | — | — | Opens surveillance mode: dim screen, lights up on a catch. Hold bottom to exit. |
| Take the tour > | — | — | A guided demo over the real screens: press the button it asks for and it really happens (the frame moves, SNIFF opens and its cursor steps down, back goes back). Shows what quiet / amber / red mean, where surveillance mode is, then you choose the fish or the cat and feed it. Hold bottom to leave. |
| Deauth (exp) | off / on | off | **Experimental** deauth-flood detection, untested against real attacks: it can miss a flood or alert on a busy network. The first time it is turned on it shows a notice; hold top again to confirm. **off**: no promiscuous capture at all, the board works as without it. **on** with Radios on: listens to Wi-Fi management frames while it scans, best effort: catches a flood that lasts a sweep or two (about 10 s); Bluetooth and battery as usual. **on** with Radios on Wi-Fi only (where it works best): a channel hopper also runs for 6 s between scans, with longer stops on channels that have networks, so a flood alerts within a few seconds. With Radios on BT only or off it hears nothing. The board transmits nothing either way. Shown as "Deauth exp" on the v1.1. Takes effect immediately. |
| Radios | off / on / Wi-Fi only / BT only | off | Which radios listen. Off, the board is a pet only and detects nothing. Wi-Fi only misses trackers and *following*; BT only misses Wi-Fi cameras and networks. Takes effect at once, no restart; a radio switched off forgets what it heard. |
| Ignored (n) > | — | — | Opens the list of ignored network names and devices: stop ignoring one (hold top, confirm) or Clear all. |
| About > | — | — | The firmware's name, version and author, its licence and where the source is. A tap or hold bottom closes it. |

Settings and the ignore list are kept on the board and survive a power cycle.
