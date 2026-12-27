# fish-n-chips sprite schema

Pixel art for this firmware lives in `art/*.json`. Running
`python3 tools/art/compile.py` turns every JSON file into generated C in
`components/ui/art.gen.{h,c}`, which the firmware links as-is, plus a
PNG preview of each sprite's first frame in `build/art-preview/` (git-ignored)
so you can check a sprite without flashing.

An art-generating model only needs to produce valid JSON that matches
this schema. Everything else is deterministic.

## Drawing in the browser

```sh
python3 tools/art/editor.py      # then open http://127.0.0.1:8030
```

A small pixel editor for these files: pencil, eraser, fill, colour picker,
frames with onion skin, a palette limited to the colours below, and an
animated preview at the size the board draws it. **Save** writes
`art/<name>.json` and runs the compiler, so the next `pio run` uses the new
art. If the file changes on disk while the page is open, the page reloads
it (or warns, if you have unsaved changes).

## File format

One JSON object per sprite file:

```json
{
  "name": "fish",
  "width": 36,
  "height": 24,
  "scale": 3,
  "palette": {
    "B": "lavender",
    "S": "purple",
    "W": "white",
    "K": "black",
    "P": "hot_pink"
  },
  "frames": [
    [
      "....................................",
      "................BBB.................",
      "...............BSSSB................",
      "...and so on, exactly height rows..."
    ]
  ],
  "frame_ms": 150,
  "loop": true
}
```

### Required fields

| Field | Type | Rules |
|---|---|---|
| `name` | string | lowercase, `[a-z0-9_]+` only. Becomes a C symbol prefix (`fish_sprite`, `fish_anim`), and the macro name (`FISH_W`, `FISH_H`, `FISH_SCALE`). |
| `width` | integer | 1 ≤ width ≤ 320. Every row string in every frame must be exactly this many characters. |
| `height` | integer | 1 ≤ height ≤ 170. Each frame must contain exactly this many row strings. |
| `scale` | integer | 1–8. How many physical display pixels each sprite pixel expands to when drawn. |
| `palette` | object | Map of **single character** → colour name. See allowed colour names below. The characters `.` and ` ` are reserved for transparency and must not appear in the palette. |
| `frames` | array | A list of frame grids. One frame = a list of `height` row strings, each `width` characters long. A static sprite has exactly one frame. |

### Optional fields

| Field | Type | Default | Meaning |
|---|---|---|---|
| `frame_ms` | integer | `100` | Milliseconds each frame of an animation is shown. Ignored for single-frame sprites. |
| `loop` | boolean | `true` | Whether the animation loops or stops on the last frame. |

### Row-string rules

- Every row string's length **must equal `width`**.
- Allowed characters: `.`, space, **and only** the keys in `palette`.
- `.` and space both mean transparent (don't draw a pixel there — whatever is already on screen shows through).

### Allowed colour names

Palette values must be one of these (lower-case, underscores).

**From `components/display/display.h`.** Every `#define COLOR_<NAME>` there is
available as `<name>`, and the generated code uses the macro itself:

```
black        white        red          green        blue
yellow       cyan         magenta      gray         dkgray
hot_pink     pink         lt_pink      purple       lavender
mint         navy         med_purple
```

**Sprite-only colours** (`EXTRA_COLORS` in `tools/art/compile.py`, from the
night-market art), emitted as RGB565 literals:

```
deep_pink    night_sky    cold_blue    snow_white   lip_pink
awning_pink  awning_yellow awning_red  wood         wood_light
wood_dark    skin         hair_dark    hair_blond   tree_green
tree_dark    lamp_yellow  gold         warm_glow
fish_orange  fish_belly   fish_fin
```

`deep_pink` is night-market's original `hot_pink`; fish-n-chips' `hot_pink`
is a lighter shade. New colour used by the UI too → add a `COLOR_*` to
`display.h`. Sprite-only → add it to `EXTRA_COLORS`. A name in both is an error.

## What the compiler emits

For each sprite named `foo`:

```c
#define FOO_W     <width>
#define FOO_H     <height>
#define FOO_SCALE <scale>

extern const anim_t foo_anim;        /* always */
extern const sprite_t foo_sprite;    /* only when frames.length == 1 */
```

In firmware, draw with:

```c
display_blit_sprite(&foo_sprite, x, y, FOO_SCALE);        /* static */
display_blit_anim  (&foo_anim,   x, y, FOO_SCALE, now_ms); /* animated */
```

Once, for all sprites, a lookup by JSON name (first frame; `NULL` if there
is no such sprite):

```c
const sprite_t *art_find(const char *name);   /* art_find("icon_airtag") */
```

## Category icons

The icons next to rows in ALERT and SNIFF are ordinary sprites that follow
a naming convention, so the UI can find them with `art_find()`:

- File `art/icon_<icon>.json`, `name` = `icon_<icon>`, **8×8**, one frame.
- A signature picks one with `"icon": "<icon>"` (see
  `tools/sigs/schema.md`). `tools/sigs/compile.py` fails if the sprite
  doesn't exist, so add the icon before the signature that uses it.
- The UI chooses the draw scale per screen and board; the file's `scale`
  only affects the PNG preview.
- `icon_ble` and `icon_wifi` are reserved for unmatched devices in SNIFF.

Existing icons: airtag, ble, bodycam, camera, car, chipolo, drone, findmy,
flock, glasses, hacktool, scooter, skimmer, smarttag, tile, wifi.

## Example: single-frame face

```json
{
  "name": "face",
  "width": 24,
  "height": 16,
  "scale": 4,
  "palette": { "K": "black", "W": "white", "P": "hot_pink" },
  "frames": [[
    "........................",
    "....KKK........KKK......",
    "...KKKKK......KKKKK.....",
    "........................",
    "....KKKKK....KKKKK......",
    "...KKKKKKK..KKKKKKK.....",
    "...KKWKKKK..KKWKKKK.....",
    "...KKKKKKK..KKKKKKK.....",
    "...KKKKKKK..KKKKKKK.....",
    "....KKKKK....KKKKK......",
    "........................",
    "...PP.....KKK.....PP....",
    "..PPPP...K...K..PPPP....",
    "...PP.....KKK.....PP....",
    "........................",
    "........................"
  ]]
}
```

## Example: two-frame blinking face

```json
{
  "name": "face_blink",
  "width": 24,
  "height": 16,
  "scale": 4,
  "frame_ms": 2000,
  "loop": true,
  "palette": { "K": "black", "W": "white", "P": "hot_pink" },
  "frames": [
    [ "...open eyes grid..." ],
    [ "...closed eyes grid (same W x H)..." ]
  ]
}
```

## Validation

The compiler fails loudly on any of:
- Wrong row count or row length
- Characters that aren't in the palette (except `.` / ` `)
- Unknown colour names
- Non-single-character palette keys
- `name` collisions across files
