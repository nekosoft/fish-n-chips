# 3D-printable cases

Fishbowl keychain cases for the **LilyGo T-Display S3**, with room for a
small LiPo under the board. Designed for the Fish & Chips workshop by
Yianna, Toby and Jocasta, and tuned for PLA on a Bambu Lab H2D (0.4 mm
nozzle, 0.2 mm layers).

| Folder | Board | Styles |
|---|---|---|
| [`t-display-s3-touch/`](t-display-s3-touch/) | T-Display S3 **Touch**: the cover glass is wider than the board | [bubble](t-display-s3-touch/bubble/), [shark](t-display-s3-touch/shark/) |
| [`t-display-s3-1.9in/`](t-display-s3-1.9in/) | T-Display S3, **1.9″ non-touch**: the screen is no wider than the board | [bubble](t-display-s3-1.9in/bubble/), [shark](t-display-s3-1.9in/shark/) |
| [`named/`](named/) | Personal versions with a name on the front (toby, yianna, jocasta) | both boards |

**bubble**: the original fishbowl, with a bubble keyring loop.
**shark**: a shark-fin keyring loop and a fin cutting through the water line.

There's no case for the T-Display v1.1 yet.

## Download

One zip per case, with every STL (colour parts and one colour) and this
guide. They're attached to each [release](https://github.com/nekosoft/fish-n-chips/releases/latest).

| Board | bubble | shark |
|---|---|---|
| T-Display S3 Touch | [zip](https://github.com/nekosoft/fish-n-chips/releases/latest/download/fish-n-chips-case-t-display-s3-touch-bubble.zip) | [zip](https://github.com/nekosoft/fish-n-chips/releases/latest/download/fish-n-chips-case-t-display-s3-touch-shark.zip) |
| T-Display S3 1.9″ | [zip](https://github.com/nekosoft/fish-n-chips/releases/latest/download/fish-n-chips-case-t-display-s3-1.9in-bubble.zip) | [zip](https://github.com/nekosoft/fish-n-chips/releases/latest/download/fish-n-chips-case-t-display-s3-1.9in-shark.zip) |

Named versions: see [named/](named/). You can also open any folder here and
download the STLs one by one.

## What's in a folder

| File | Part | Colour |
|---|---|---|
| `lid.stl` | lid | body |
| `lid_seaweed.stl` | seaweed on the lid | green |
| `lid_scene.stl` | water line, pebbles (and fin, or name) | dark |
| `lid_buttons.stl` | button caps | dark |
| `base.stl` | base | body |
| `base_back.stl` | badge on the back | dark |
| `one-colour/lid.stl`, `one-colour/base.stl` | lid and base without the colour pockets | any |

The colour parts are 0.4 mm (two-layer) inlays, flush with the face. The
STLs are already in place relative to each other, so don't move them
separately.

## Printing

- **Material:** PLA. The snap clips are sized for PLA.
- **Orientation:** as the files come. Lid face down, base back down. No
  supports.
- **Colour (Bambu Studio / OrcaSlicer):** select `lid.stl`,
  `lid_seaweed.stl`, `lid_scene.stl` and `lid_buttons.stl` together and
  import them; answer **Yes** to "load as a single object with multiple
  parts". Do the same with `base.stl` + `base_back.stl`. Then give each part
  its filament in the object list.
- **One colour:** print `one-colour/lid.stl` and `one-colour/base.stl`.

## Putting it together

1. **Battery (optional):** a 3.7 V LiPo up to **37 × 26 × 6 mm** fits flat
   on the floor of the base (up to 7 mm thick in the 1.9″ case). Plug it
   into the board's battery connector first. LilyGo's suggested
   50 × 18 × 7 mm battery is too long.
2. **Board:** screen up, USB-C lined up with the opening in the base, then
   press it down onto the ledges along its long edges.
3. **Lid:** press it straight down until the clips on both long sides click.
   To open it, use the notches in the middle of the top and bottom edges.
4. **Buttons:** press the two round caps on the lid. Reset is the small
   hole in the side (a paperclip).

## Sizes

| Case | Size (W × H × D) | With keyring |
|---|---|---|
| Touch | 86 × 46.3 × 20.2 mm | 55.8 mm tall (bubble), 60.3 mm (shark) |
| 1.9″ non-touch | 86 × 41.7 × 19.6 mm | 51.2 mm tall (bubble), 55.7 mm (shark) |

The keyring hole is 4.5 mm.

## Licence

Same as the rest of the project: GPL-3.0 (see [LICENSE](../LICENSE)).
