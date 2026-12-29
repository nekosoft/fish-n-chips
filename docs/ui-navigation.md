# UI navigation review

A map of how the device is navigated today, written to be checked by hand
against a board, followed by what makes it hard to use and three ways to
redesign it. The redesign is parked on the [roadmap](roadmap.md#parked-navigation-redesign)
while the radio work continues.

!!! note "Since 26 December 2026"
    The bottom bar is now a column of icons down the right-hand edge
    (magnifier, bell, gear), and the buttons follow one rule: they sit one
    above the other, top = up, bottom = down, hold top = open or select,
    hold bottom = back out one level. The map and wireframes below are up
    to date; the button tables and the review after them describe the
    firmware of 8 December (LEFT = today's bottom button, RIGHT = top). For
    today's controls see the [README](index.md).

!!! warning "Status"
    This describes the firmware on the `feat/detail-screen` branch as of
    8 December 2026, read from the code (`components/ui/ui.c`,
    `components/input/`). It has **not** been checked on a device by the
    author. Tick the boxes in [Review checklist](#review-checklist) as you
    confirm or contradict each part.

## The hardware we navigate with

Two push buttons and, on some boards, a touch panel. This review is about
the **two-button** case, which every board has.

| Role in the code | T-Display S3 pin | With "Upside down" ON (the default) | With it OFF |
|---|---|---|---|
| `LEFT` | — | the KEY button (GPIO 14) | the BOOT button (GPIO 0) |
| `RIGHT` | — | the BOOT button (GPIO 0) | the KEY button (GPIO 14) |

The code calls the buttons *left* and *right*. On the board, both sit on
one short edge beside the USB port, so with the screen in landscape they
are **one above the other**, not side by side. Nothing on screen says which
is which. This mismatch is the first finding below.

## Gestures

| Gesture | How it is detected | Notes |
|---|---|---|
| **Tap** | released in under 600 ms | acts on release, not on press |
| **Hold** | still down after 600 ms | acts at 600 ms, while still held; the release then does nothing |
| **Wake** | any press while the screen is off | only turns the screen on; that press does nothing else |

There is no double-tap and no pressing both buttons together.

## Map: buttons only

Since 26 December 2026 the buttons follow one rule everywhere. They sit one
above the other: tap top = up, tap bottom = down, hold top = open or
select, hold bottom = back out one level. Below, T = top, B = bottom.

```mermaid
stateDiagram-v2
    direction LR
    [*] --> HOME
    HOME --> HOME: tap B / tap T (move highlight)
    HOME --> SNIFF: hold T (SNIFF highlighted)
    HOME --> ALERT: hold T (ALERT highlighted)
    HOME --> SETTINGS: hold T (SET highlighted)
    HOME --> OFF: hold B (screen off)
    OFF --> HOME: any press

    SNIFF --> DETAIL: hold T
    ALERT --> DETAIL: hold T
    DETAIL --> DETAIL: tap B / tap T (next / previous page)
    DETAIL --> PROMPT: hold T ("ignore this device?")
    PROMPT --> DETAIL: hold T (yes) / hold B (no)
    DETAIL --> SNIFF: hold B (if opened from SNIFF; back on that device)
    DETAIL --> ALERT: hold B (if opened from ALERT; back on that device)

    SNIFF --> HOME: hold B
    ALERT --> HOME: hold B
    SETTINGS --> HOME: hold B

    SETTINGS --> HOME: hold T on "Take the tour" (the tour runs over HOME and SNIFF)
    SETTINGS --> SURVEILLANCE: hold T on "Surveillance"
    SURVEILLANCE --> HOME: hold B
```

There is no direct path between SNIFF, ALERT and SETTINGS: every move
between them goes through HOME.

## What each button does, screen by screen

| Screen | Tap LEFT | Tap RIGHT | Hold LEFT | Hold RIGHT |
|---|---|---|---|---|
| **HOME** | Move the bar highlight: SNIFF → ALERT → SET → SNIFF. HOME itself is skipped. | Open the highlighted item. If nothing is highlighted yet, opens **ALERT**. | nothing (already home) | nothing |
| **SNIFF / ALERT** | Selection **down** one row; wraps from the last row to the first (SNIFF: to its order row). SNIFF's divider lines are skipped. | Selection **up** one row; wraps from the first row to the last (SNIFF: via its order row). | Go to HOME | Open the selected device (DETAIL). On SNIFF's order row, where SNIFF opens: the next order. |
| **DETAIL** | Switch page: INFO ↔ PACKET | **Ignore / un-ignore** this device, immediately | Go to HOME | Back to the list it came from |
| **SETTINGS** | Next row (down); wraps | Change the selected setting, immediately | Go to HOME | nothing |
| *(screen off)* | Wake | Wake | Wake | Wake |

What "change the setting" does on each row:

| Row | Tap RIGHT does | Confirmation |
|---|---|---|
| Screen timeout | cycles 30 s → 1 min → 5 min → never | none needed |
| Character | cat ↔ fish | none needed |
| Upside down | flips the screen **and restarts the device** | none |
| Radios | off → on → Wi-Fi only → BT only → off, at once (no restart) | none needed |
| Deauth (exp) | off ↔ on, applies at once | the experimental notice, the first time it is turned on |
| Forget ignored (n) | **clears the whole ignore list** | none |

## Map: touch (boards with a panel)

Listed for completeness; it is a second, separate way of doing everything.

| Where | Gesture | Does |
|---|---|---|
| Icon rail, any screen | tap an icon | go to that screen |
| HOME scene | tap | pet the character (heart) |
| SNIFF / ALERT row | tap | select it |
| SNIFF / ALERT row, already selected | tap | open DETAIL |
| SNIFF / ALERT row | long-press | ignore / un-ignore that device |
| SNIFF order row | tap | the next order |
| SNIFF divider line | tap | nothing |
| DETAIL strip | tap PACKET / INFO, IGNORE, BACK | as labelled |
| SETTINGS row | tap | select **and** change it |

## What the screens look like

Wireframes of the 320×170 screen, not to scale.

```
HOME                                   SNIFF (opens on the order row; ALERT has no
                                       order row or dividers)
+-------------------------------+----+ +-------------------------------+----+
| all quiet, 1 tag     BAT 87%  |    | | 12  hold top: change BAT 87%  |    |
|                               +----+ | > Sort: strongest             +----+
|      (cat or fish scene)      |MAG | |   MATCHED (2) --------------- |MAG |
|                               +----+ | # [icon] Apple FM   -56 now   +----+
|                               |BELL| | # [icon] Tile       -71 3s    |BEL2|
|                               +----+ |   OTHERS (10) --------------- +----+
|                               |GEAR| |   [icon] BT 4A1F09  -80 40s   |GEAR|
+-------------------------------+----+ +-------------------------------+----+

DETAIL (INFO page)                     SETTINGS
+-------------------------------+----+ +-------------------------------+----+
| WHAT IS THIS?        BAT 87%  |    | | hold top: change     BAT 87%  |    |
| [icon] Tile             INFO  +----+ | > Screen timeout     1m       +----+
| A Tile Bluetooth tracker, ... |MAG | |   Character        fish       |MAG |
| Why: service FEED (sure)      +----+ |   Start surveillance >        +----+
| Signal: -71 dBm, further off  |BEL2| |   Ignored (2) >               |BELL|
| Last heard: 3s  in range 4m   +----+ |                               +----+
| PACKET  |  IGNORE  |  BACK    |GEAR| |                               |FEED|
+-------------------------------+----+ +-------------------------------+----+
```

The icon rail (bottom bar, before) is drawn on every screen, but with buttons it can only be
operated from HOME. Elsewhere it shows where you are and nothing more.

## How many presses common tasks take

| Task, starting from HOME | Presses | Of which holds |
|---|---|---|
| Open ALERT (nothing highlighted) | 1 | 0 |
| Open SNIFF | 2 | 0 |
| Open SETTINGS | 4 | 0 |
| See what the 3rd device in SNIFF is | 5 | 1 |
| …then read its packet | 6 | 1 |
| …then get back to HOME | 7 | 2 |
| Ignore the 3rd device in SNIFF | 6 | 1 |
| Switch the character to fish | 6 | 0 |
| From SNIFF, go to ALERT | 2 | 1 |
| From ALERT, go to SNIFF | 3 | 1 |
| From SNIFF, go to SETTINGS | 5 | 1 |

## Why it is confusing

Findings, most important first.

1. **The button names don't match where the buttons are.** The firmware
   thinks in left and right; the buttons are stacked. In a list the "left"
   button moves the selection down. If that button is the upper one in your
   hand, pressing the top button to go down feels backwards, which matches
   what you reported.
2. **Two navigation models are mixed.** On HOME and in SETTINGS it is
   *one button moves, the other acts*. In SNIFF and ALERT it is *one button
   is down, the other is up*, and acting needs a hold. You have to remember
   which model the current screen uses.
3. **The same button means six different things.** Across screens, tap
   RIGHT is: open, move up, ignore, change a setting, enable, and (when
   nothing is highlighted on HOME) "open ALERT".
4. **Hold RIGHT means opposite things.** In a list it goes *deeper* (open
   the device). On the detail screen it goes *back*. On the other screens it
   does nothing.
5. **Hold LEFT always jumps to HOME**, never back one level, so leaving a
   detail screen for its list uses a different gesture than leaving the list.
6. **Holds are invisible and slow.** Nothing shows that a hold is
   available, that one is in progress, or that 600 ms have passed. A hold
   released slightly early becomes a tap, which does something else: on the
   detail screen, an early release of "hold RIGHT to go back" **ignores the
   device**.
7. **Irreversible actions fire on a single tap.** Ignore, "Forget
   ignored", and "Upside down" (which restarts) have no confirmation.
8. **The bar promises more than it does.** It is on every screen, but only
   HOME can move its highlight. Going from ALERT to SNIFF means hold, tap,
   tap; from SNIFF to SETTINGS, hold and four taps.
9. **Hidden defaults.** On HOME, the first tap RIGHT opens ALERT although
   HOME is the item highlighted; the highlight then skips HOME.
10. **Hints are partial.** Only the list header ("hold R=info") and the
    detail strip say what a button does, and they use L and R, which are
    the names from finding 1.
11. **Touch is a different interface, not the same one with fingers.** It
    has its own rules (tap twice to open, long-press to ignore), so the
    documentation and the mental model double.

Counted up: 5 screens × 4 gestures gives 20 slots; 16 are bound, to 13
different meanings (move highlight, open, down, up, home, open device,
flip page, ignore, back, next row, change, cancel, enable), and a user has
to learn which model each screen uses.

## Principles for a redesign

Whatever shape it takes, these would remove most of the findings:

- **Name buttons by where they are** and show a legend for both on every
  screen, in the same place.
- **One model everywhere.** The same gesture does the same kind of thing on
  every screen.
- **Back means one level up.** One gesture, everywhere.
- **No action that only a hold can reach**, or at most one hold with one
  meaning.
- **Confirm what can't be undone.**
- **Touch mirrors the buttons**: tapping a thing does what selecting it
  with the buttons does.

## Three options

Each is described for two stacked buttons, called **TOP** and **BOTTOM**
here (to be confirmed against the board).

### Option A: Next and Select (recommended)

One button moves, the other acts, on every screen. Everything you can do
is a highlightable item, including Back.

| Button | Does, everywhere |
|---|---|
| Tap **BOTTOM** | **Next**: move the highlight to the next item (wraps) |
| Tap **TOP** | **Select**: do the highlighted thing |
| Hold **TOP** | **Back** one level (optional shortcut; a Back item is always on screen too) |

- HOME: Next cycles the bar; Select opens.
- Lists: Next walks down the rows; the last item is *Back*. Select opens
  the device.
- Detail: items are *Packet*, *Ignore*, *Back*. Ignore asks "Ignore this
  device? No / Yes".
- Settings: Next walks the rows, Select changes one; *Back* is the last row.
- A fixed legend at the bottom of every screen: `▼ next   ● select`.

For: one rule to learn; no hold is ever required; it is the model HOME and
SETTINGS already use, so half the UI doesn't change. Against: no "up", so
overshooting a long list means going round again (mitigated by keeping
recognised devices at the top and wrapping).

### Option B: Up and Down, hold to select

The buttons match their positions: TOP is up, BOTTOM is down.

| Button | Does, everywhere |
|---|---|
| Tap **TOP** | Up / previous |
| Tap **BOTTOM** | Down / next |
| Hold **BOTTOM** | Select |
| Hold **TOP** | Back one level |

For: the most physically natural for scrolling; long lists are easy in
both directions. Against: every action is a hold, and holds are what feel
unnatural today. It would need a visible hold indicator (a bar that fills)
to be usable.

### Option C: Tabs and items

Split the two jobs between the buttons: one walks between screens, the
other walks within a screen.

| Button | Does, everywhere |
|---|---|
| Tap **TOP** | Next **screen**: HOME → SNIFF → ALERT → SET → HOME |
| Tap **BOTTOM** | Next **item** on this screen |
| Hold **BOTTOM** | Select the item |

For: the bottom bar finally means something on every screen, and any
screen is at most three taps away. Against: still one hold; the detail
screen doesn't fit the tab ring neatly, so it needs its own rule.

### Side by side

| | Today | A: Next / Select | B: Up / Down | C: Tabs / items |
|---|---|---|---|---|
| Rules to learn | 13 meanings, 2 models | 2 (+1 optional) | 4 | 3 |
| Holds required | yes, 3 kinds | none | for every action | for every action |
| Can move up a list | yes | no (wraps) | yes | no (wraps) |
| HOME → detail of 3rd SNIFF row | 5 presses, 1 hold | 5 taps | 5 presses, 2 holds | 4 presses, 1 hold |
| ALERT → SNIFF | 3 presses, 1 hold | 3 presses (using the Back shortcut) | 3 presses, 2 holds | 3 taps |
| Change character to fish | 6 taps | 6 taps | 6 presses, 2 holds | 5 presses, 1 hold |

The recommendation is **A**, because it removes the two things you named,
direction confusion and unnatural long presses, at the cost of a few extra
taps in long lists. A reasonable variant is A with C's idea folded in:
make the bar reachable from every screen by putting *Menu* as the first
item of each screen.

## Review checklist

Hold the board the way you normally do, with the screen in landscape, and
check each line against the tables above.

Physical layout:

- [ ] Which button is nearer the **top** of the device in your hand: the
  one that moves the HOME highlight (`LEFT`), or the one that opens things
  (`RIGHT`)?
- [ ] Is "Upside down" ON or OFF on your board?
- [ ] Where is the USB port: on your left or your right?

Behaviour matches the tables:

- [ ] HOME: tap LEFT cycles SNIFF → ALERT → SET and skips HOME
- [ ] HOME: tap RIGHT with nothing highlighted opens ALERT
- [ ] SNIFF / ALERT: tap LEFT moves down, tap RIGHT moves up, both wrap
- [ ] SNIFF / ALERT: hold RIGHT opens the device
- [ ] DETAIL: tap LEFT flips INFO / PACKET
- [ ] DETAIL: tap RIGHT ignores at once, with no confirmation
- [ ] DETAIL: hold RIGHT goes back to the list
- [ ] Everywhere: hold LEFT goes to HOME
- [ ] SETTINGS: tap LEFT moves down, tap RIGHT changes
- [ ] SETTINGS: "Upside down" restarts without asking
- [ ] Screen off: the first press only wakes

Your call:

- [ ] Which option (A, B, C, or a mix) should we prototype?
- [ ] Should touch boards keep their own shortcuts, or mirror the buttons
  exactly?
- [ ] Is the bottom bar worth its space on screens where it can't be used?
