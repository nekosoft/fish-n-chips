# Device checklist: T-Display S3

Run on the board before tagging a release. Tick each box as it passes; note
anything odd under the scenario.

**The rule:** the two buttons sit one above the other. **Top** = up,
**bottom** = down. **Hold top** = open / select, **hold bottom** = back out
one level.

**The rail:** four icons down the right-hand edge, top to bottom: magnifier
(SNIFF), bell (ALERT), gear (SETTINGS), flakes (FEED). A white frame shows
which one is highlighted. HOME isn't on it: hold bottom gets you there.

Firmware: whatever you are about to tag; note the commit here when you run it.

Start from a clean board: `pio run -e tdisplay_s3 -t erase`, then
`pio run -e tdisplay_s3 -t upload`, so no earlier settings or ignore list
colour the results. Do the same before a board goes to someone else. An erased
board boots to the fish.

## HOME

- [ ] 1. Just after power-on nothing is framed, and hold top does nothing.
- [ ] 1b. The top line turns blue and says "tap: pick a screen" for a few
  seconds after power-on, then goes back to "all quiet…".
- [ ] 1c. Each tap: the top line says "hold top: SNIFF" / "hold top: ALERT" /
  "hold top: SETTINGS" / "hold top: feed" (or "no alerts right now" on the
  bell) for about 4 s.
  Coming back HOME shows it again for the framed icon.
- [ ] 2. Tap bottom a few times: the frame steps down the rail, magnifier →
  bell → gear → flakes → magnifier. Tap top: it steps up the same way.
- [ ] 3. Frame the gear, hold top: SETTINGS opens. Same for the magnifier
  (SNIFF). With an alert on, same for the bell (ALERT).
- [ ] 4. An alert coming in turns the bell red (no number on it), but doesn't
  move the frame or frame the bell on its own.
- [ ] 5. No alert: frame the bell, hold top. It stays on HOME and a box says
  "No alerts right now" for about 2 s, with "All quiet." or a pointer to
  SNIFF underneath.
- [ ] 6. Hold bottom on HOME: the screen goes off and stays off when you let
  go. Any press wakes it, and that press does nothing else.

- [ ] 6b. Fish character: the big lantern standing in the sand on the left
  (handle on top, caged glass, weed round it) clearly reads as a lantern; it is
  dark when quiet and on a "?", and its red light flashes on and off on a "!". The fish
  swims in front of it; its foot looks buried in the sand.

- [ ] 6c. Frame the feed icon (a heart, bottom of the rail; top line says
  "hold top: feed"), hold top: flakes fall in one by one; the fish swims over calmly
  (no rapid flipping left and right), stops at a flake, bobs and nibbles it
  smaller with little bubbles, then a heart. Leftovers lie on the sand, then
  vanish.
- [ ] 6d. Tap the feed icon from SNIFF: back HOME and food drops.
- [ ] 6d1. Cat character: feed drops a fish, a donut and a fish onto the
  street, big enough to tell what they are; the cat trots to each, stops,
  bobs while munching (the treat turns to crumbs), and gets a heart. The
  treats and the fish's flakes are in front of the pet, not hidden by it.

- [ ] 6d2. Lantern demo (`-DFNC_DEMO_LANTERN`): every 20 s it goes off →
  solid amber (bell amber, fish "?") → red light flashing on and off (bell
  red, fish "!") → off. No glow around the lantern; it's obviously on
  the whole phase. The bell has no number.
- [ ] 6e. Near a doorbell or home camera (medium) and nothing high: bell
  amber, fish "?" (not "!"), lantern solid amber; ALERT lists
  it with an amber bar. Anything high: bell red, fish "!", lantern red.

## Coming back

- [ ] 7. Open SETTINGS from the gear, hold bottom: back on HOME with the gear
  still framed. Tap bottom: the frame goes on to the magnifier (wraps).
- [ ] 8. Open SNIFF, hold bottom: back on HOME with the magnifier framed.
- [ ] 9. Open SETTINGS, move to Character, back out, open SETTINGS again: it
  reopens on Character.
- [ ] 10. Open SNIFF from HOME: it starts at the top of the list.

## SNIFF / ALERT

- [ ] 11. Tap bottom scrolls down, tap top scrolls up; both wrap at the ends.
- [ ] 12. The status bar (now big text) shows the count and "hold top: info".
- [ ] 13. Hold top on a row: its detail screen opens. Hold bottom in the
  list: back to HOME.

## DETAIL

- [ ] 14. Text is big enough to read. The header (icon, name, severity)
  stays put while the text below it scrolls; a scroll bar shows on the right
  when there's more.
- [ ] 15. Tap bottom: the next screenful (strip says "bot: more"); at the end
  of a page, the next page (INFO → PACKET). Tap top: back up, and from the
  top of a page to the end of the previous one.
- [ ] 15b. The strip along the bottom reads "bot: more" or "bot:PACKET",
  "hold top:IGNORE", "hold bot:BACK", all readable, nothing cut off.
- [ ] 16. Hold bottom: back to the list you came from, on the same row. Hold
  bottom again: HOME, with that list's icon framed.
- [ ] 17. Hold top: "Ignore this device?" appears, with "hold bottom: no" and
  "hold top: yes". Hold bottom: it closes, nothing changes.
- [ ] 18. Hold top, then hold top again: ignored (grey bar in SNIFF). Open it
  again, hold top: it asks "Stop ignoring it?". Yes: back to normal.

## Evil twins

- [ ] 18b. Somewhere with a big mixed-hardware network (an office, a venue): the bell does NOT light for its mixed-hardware
  networks. In SNIFF they show as "TWIN? …" rows with a purple bar.
- [ ] 18c. Open one (hold top): header shows the name and INFO; the text says
  why (different makers); access points are grouped under "Maker
  XX:XX:XX, n:" with channel, signal and security. Scroll with taps.
- [ ] 18d. Hold top, hold top again: "network ignored"; the row's bar turns
  grey and the header says IGNORED. Do it again to stop ignoring it.
- [ ] 18e. SETTINGS → "Ignored (n) >" lists the network by name (Wi-Fi
  icon); stop ignoring it there and it's back to normal in SNIFF.
- [ ] 18f. After 5+ minutes in one place, switch on a phone hotspot named
  like a network around you (e.g. the venue's Wi-Fi): a "NEW AP? …"
  row appears in SNIFF (purple, not red; the bell stays quiet).
- [ ] 18g. Open it: the reason says when it appeared and how loud; in the
  access point list it's marked NEW. It drops out of SNIFF after 10 min.

## SETTINGS

- [ ] 19. The status bar says "hold top: change" ("hold top: start" on
  "Start surveillance >", "hold top: open" on "Ignored (n) >" and
  "About >"); all seven rows fit with nothing drawn over them, and the
  action rows are cyan.
- [ ] 19b. "About >" shows fish-n-chips, the version (as on the splash),
  "by Yianna Paris", "aka punk_fairybread", the licence and the repo. A
  tap or hold bottom goes back to SETTINGS.
- [ ] 20. Taps move between rows and change nothing. There is no Upside down
  row any more.
- [ ] 20b. Ignore a device from its detail screen, then open SETTINGS →
  "Ignored (n) >": it's listed by what it was ("Tile …A1:B2:C3"), with its
  icon. Older entries say "device".
- [ ] 20c. Taps move through the list; hold top on an entry: "Stop ignoring
  it?"; hold bottom: nothing changes; hold top, hold top: gone from the list
  ("not ignored"), and it can alert again.
- [ ] 20d. Hold top on "Clear all (n)": "Forget all n?"; yes empties the list
  and it says "Nothing ignored" with how to ignore things.
- [ ] 20e. Hold bottom in the list: back to SETTINGS, on the Ignored row.
- [ ] 21. Hold top on Screen timeout and Character: the value changes.
- [ ] 22. There is no Drone WiFi RID row (hidden until it does something).
- [ ] 23. Hold bottom in SETTINGS: back to HOME.

## Tour

- [ ] T1. SETTINGS → "Take the tour >" ("hold top: start"): HOME opens with
  the fish (even if the cat was chosen) and a panel at the top, "1/19".
- [ ] T2. Each button step only moves on with the right button, and the
  action really happens: the frame moves down to the magnifier, down to the
  bell, up to the magnifier. A wrong button shows a hint and does nothing.
- [ ] T3. Hold top really opens SNIFF (with the panel over it, saying it
  lists the 2.4 GHz devices it detects, Bluetooth and Wi-Fi); hold bottom
  really goes back HOME.
- [ ] T4. Quiet / amber / red: the bell, the fish and the lantern react.
- [ ] T5. Down to the gear; hold top really opens SETTINGS, with the panel
  at the bottom so the rows show; tap bottom moves to Character.
- [ ] T6. Hold top on Character really swaps fish and cat (as often as you
  like); a tap moves on; hold bottom goes back HOME with your pet; down to
  the heart.
- [ ] T7. "Your fish/cat is hungry!": hold top really drops the food and the
  pet eats it.
- [ ] T8. Last step, tap: "tour done"; the bell and pet show the real state.
- [ ] T9. Hold bottom on any other step: "tour ended", and the pet you had
  before the tour is back.
- [ ] T10. Text fits in every panel; the screen doesn't time out mid-tour.
- [ ] T11. Every panel's corner says "hold BOTTOM: exit" (except the two
  hold-bottom lessons, which show just the step number).

## SURVEILLANCE

- [ ] 24. Hold top on "Start surveillance >": the dim pond shows, in big text. Readable
  at 3% indoors? Near a window? The bottom line takes turns: "hold bottom:
  exit".
- [ ] 25. Tap: full brightness for about 10 s, then dim again. The timer,
  battery and counts make sense.
- [ ] 26. Hold top: nothing happens. Hold bottom: HOME at normal brightness,
  gear still framed.
- [ ] 27. Start it, power-cycle the board: it comes back in surveillance mode
  with "last run …, …% left".
- [ ] 28. Leave it somewhere busy: a catch card appears, its text fits, a tap
  puts it away. Two catches at once show one after the other ("#1 +1").
  Nibbles show as amber text under the water.
- [ ] 29. Battery day: charge, unplug, start surveillance, leave it all day.
  Then charge, power on, and write down the "last run" time and battery.

## Surveillance catch cards (demo build)

Flash with `PLATFORMIO_BUILD_FLAGS="-DFNC_DEMO_CATCHES" pio run -e tdisplay_s3 -t upload`.
It starts in surveillance mode and plays one of each, 5 s after the last
card is put away (tap) or times out (30 s). Every card says "tap: put
away" along the bottom. For every card check: header
colour, icon, label not cut off, the text wraps cleanly and is readable,
the fish wriggles on the hook, the footer shows signal and age, the screen
goes back to dim afterwards.

- [ ] D1. Ring: AMBER header (medium), camera icon, a camera line.
- [ ] D2. Meta glass: RED header, glasses icon, a camera-glasses line.
- [ ] D3. Axon: red, body-cam icon, a police-gear line.
- [ ] D4. Flock cam: red, plate-camera icon, a plate-reader line.
- [ ] D5. Drone RID: red, drone icon, a drone line.
- [ ] D6. Flipper: amber, hacking-tool icon, a hacking-tool line.
- [ ] D7. BLE serial: amber, skimmer icon, a card-reader line.
- [ ] D8. "21m Apple away!": red, AirTag icon, a tracker-following line.
- [ ] D9. "BLE SPAM x12!": red, Bluetooth icon, a popup-flood line; the
  footer shows only the age (no dBm).
- [ ] D10. "TWIN! CafeFreeWiFi": red, Wi-Fi icon, an evil-twin line; no dBm.
- [ ] D11. Genetec then Verkada: the first card says "#n +1"; tap, and the
  second follows straight away.
- [ ] D12. Tile nibble: no card, the screen stays dim; "nibble: Tile" in
  amber under the water and the bobber dips, for about 15 s.
- [ ] D13. The pond's counters match: caught 11, nibbles 1 (then it loops).
- [ ] D14. Afterwards flash a normal build. It comes back in surveillance
  mode (the demo turned it on); hold bottom to reel in.

## Touch

- [ ] 30. Tap each rail icon: it goes there. Tap the bell with no alert: the
  "No alerts right now" box, and you stay put.
- [ ] 31. In a list: tap selects, tap again opens, long-press ignores.
- [ ] 32. On a detail screen: tap the strip buttons; IGNORE opens the prompt,
  left half = no, right half = yes.
- [ ] 33. Tap a SETTINGS row: it changes. Tap the fish or cat: a heart.

## All the way through

- [ ] 33b. The big status bar never runs into the battery figure, on any
  screen (HOME with tags and Apple devices around is the longest).
- [ ] 34. Nothing is cut off by the rail; hints and boxes don't overlap
  anything they shouldn't.
- [ ] 35. Holds never register as taps, and taps never as holds.

## Notes
