# Limits

<!-- include "README.md:limits" -->
*What it can't see is in the [README](../README.md#what-it-cant-see).*
<!-- /include -->

## Other things to know

- **Following has no GPS.** A tag parked next to you while you sit still for
  20 minutes looks the same as one travelling with you. Ignore your own tags.
- **Tables are small.** Each radio shows 32 devices at a time. Recognised
  ones are kept first: Wi-Fi examines up to 96 access points per scan, and
  the Bluetooth table recycles unrecognised devices before recognised ones.
- **Most signatures are untested in the field.** Only Apple Find My, Apple
  away and Google tag have been seen against real devices so far. Each
  signature's caveats are in the [catalogue](signatures/catalogue.md).
- **Extended adverts are heard but not yet confirmed.** The S3 build now
  scans for BLE 5 extended adverts and the long-range (coded) PHY. It still
  hears ordinary devices as before, but it has not been tested against a
  device that sends extended adverts. Only the first 31 bytes of a long
  advert are kept for the packet view, and an advert that arrives in
  pieces is classified piece by piece.
- **Remote ID is decoded from Bluetooth only, and never seen from a real
  drone.** The decoder is tested against messages built from the published
  format. Many drones send Remote ID over Wi-Fi instead, which this
  firmware does not decode yet. What a drone reports is self-declared: the
  firmware does not check the authentication messages.
- **It only hears what's sent.** Both scans are passive: the board sends
  nothing, so it hears beacons and adverts but not what a device only says
  when asked (Bluetooth scan responses, Wi-Fi probe responses to its own
  probes). See [Architecture](architecture.md#radios).
- **Deauth detection is experimental and off by default.** It has not
  been tested against real attacks; it can miss a flood or alert on a busy
  network. A flood's sender can't be named either: the board sees that a network's
  devices are being knocked off, but not who is doing it: the frames carry
  whatever sender address the attacker chose. "Probably forged" and the
  signal strength are the only hints. It hears 2.4 GHz only, so a flood on
  5 GHz goes unseen. With Bluetooth on too it listens on the scan's time
  (a few hundred ms a channel a sweep), so a short burst can be missed;
  Radios on Wi-Fi only gives it its own channel hopping.
  The thresholds are starting guesses, not yet tuned against real floods.
- **Nothing is logged.** Sightings live in RAM and are gone at power-off.
  Only settings and the ignore list are stored.

What would need different hardware is listed in the
[roadmap](roadmap.md#limits-that-need-other-hardware). What is relevant in
Europe but out of reach is in
[Research and history](plan-surveillance-detector.md#europe).
