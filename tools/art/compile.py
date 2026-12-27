#!/usr/bin/env python3
"""Compile JSON sprite files in art/ into C code.

Reads  art/*.json
Writes components/ui/art.gen.h  and  components/ui/art.gen.c
       build/art-preview/<name>.png  (first frame at the sprite's scale, to
       eyeball a sprite without flashing; build/ is git-ignored)

The schema is specified in tools/art/schema.md. Any valid JSON that
matches that schema becomes a sprite_t (and anim_t) the firmware can
blit via display_blit_sprite / display_blit_anim.

Fail loud: anything invalid raises SystemExit with a clear message.
"""

from __future__ import annotations

import json
import re
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path
from typing import Any

# ---------------------------------------------------------------------------
# Palette. Every colour name allowed in JSON maps to an RGB565 value plus the
# C expression the generated code uses for it:
#
#  * Every `#define COLOR_<NAME> 0xNNNN` in components/display/display.h is
#    available as `<name>` (lower-case) and emitted as the macro, so the
#    firmware's palette and the sprites can't drift apart.
#  * EXTRA_COLORS adds sprite-only colours (from the night-market art),
#    emitted as hex literals.
# ---------------------------------------------------------------------------
DISPLAY_H = Path(__file__).resolve().parents[2] / "components" / "display" / "display.h"
COLOR_DEFINE_RE = re.compile(r"^#define\s+COLOR_([A-Z0-9_]+)\s+(0x[0-9A-Fa-f]{4})\b", re.M)

EXTRA_COLORS: dict[str, int] = {
    # night-market palette
    "deep_pink":     0xFA14,  # night-market's "hot_pink"; fish-n-chips' hot_pink is lighter
    "night_sky":     0x10C7,  # deep indigo background
    "cold_blue":     0x4AF1,
    "snow_white":    0xF79F,
    "lip_pink":      0xB1AD,
    "awning_pink":   0xD1F1,
    "awning_yellow": 0xFF29,
    "awning_red":    0xC9E7,
    "wood":          0x8AC6,
    "wood_light":    0xC449,
    "wood_dark":     0x59C3,
    "skin":          0xFEB6,
    "hair_dark":     0x3983,
    "hair_blond":    0xEE6D,
    "tree_green":    0x2C47,
    "tree_dark":     0x128A,
    "lamp_yellow":   0xFF2B,
    "gold":          0xE5A5,
    "warm_glow":     0xFDCD,
    # fish character
    "fish_orange":   0xFC65,
    "fish_belly":    0xFE4F,
    "fish_fin":      0xE283,
}


def load_colors() -> dict[str, tuple[str, int]]:
    """name -> (C expression, RGB565)."""
    colors: dict[str, tuple[str, int]] = {}
    for macro, value in COLOR_DEFINE_RE.findall(DISPLAY_H.read_text(encoding="utf-8")):
        colors[macro.lower()] = (f"COLOR_{macro}", int(value, 16))
    for name, value in EXTRA_COLORS.items():
        if name in colors:
            raise SystemExit(f"error: EXTRA_COLORS[{name!r}] shadows COLOR_{name.upper()} in display.h")
        colors[name] = (f"0x{value:04X}", value)
    return colors


COLORS = load_colors()

# Largest screen we support (T-Display S3 landscape). Sprites meant for both
# boards should also fit 240x135; the UI picks a scale per board.
MAX_W, MAX_H = 320, 170

NAME_RE = re.compile(r"^[a-z][a-z0-9_]*$")

# ---------------------------------------------------------------------------

class SpriteError(SystemExit):
    def __init__(self, path: Path, msg: str):
        super().__init__(f"[art] {path.name}: {msg}")


def validate(sprite: dict[str, Any], path: Path) -> None:
    required = {"name", "width", "height", "scale", "palette", "frames"}
    missing = required - sprite.keys()
    if missing:
        raise SpriteError(path, f"missing required fields: {sorted(missing)}")

    name = sprite["name"]
    if not isinstance(name, str) or not NAME_RE.match(name):
        raise SpriteError(path, f"bad name {name!r}; must match ^[a-z][a-z0-9_]*$")

    for int_field in ("width", "height", "scale"):
        v = sprite[int_field]
        if not isinstance(v, int) or v <= 0:
            raise SpriteError(path, f"{int_field} must be a positive integer, got {v!r}")
    if sprite["width"] > MAX_W or sprite["height"] > MAX_H:
        raise SpriteError(path, f"dimensions {sprite['width']}x{sprite['height']} exceed largest display {MAX_W}x{MAX_H}")
    if sprite["scale"] > 8:
        raise SpriteError(path, "scale must be <= 8")

    palette = sprite["palette"]
    if not isinstance(palette, dict) or not palette:
        raise SpriteError(path, "palette must be a non-empty object")
    for key, color in palette.items():
        if not isinstance(key, str) or len(key) != 1:
            raise SpriteError(path, f"palette key {key!r} must be a single character")
        if key in (".", " "):
            raise SpriteError(path, f"palette key {key!r} is reserved for transparency")
        if color not in COLORS:
            raise SpriteError(
                path,
                f"unknown colour {color!r} for key {key!r}; allowed: {sorted(COLORS)}",
            )

    frames = sprite["frames"]
    if not isinstance(frames, list) or not frames:
        raise SpriteError(path, "frames must be a non-empty list")
    allowed_chars = set(palette.keys()) | {".", " "}
    width, height = sprite["width"], sprite["height"]
    for fi, frame in enumerate(frames):
        if not isinstance(frame, list) or len(frame) != height:
            raise SpriteError(path, f"frame {fi} has {len(frame)} rows, expected {height}")
        for ri, row in enumerate(frame):
            if not isinstance(row, str):
                raise SpriteError(path, f"frame {fi} row {ri} must be a string")
            if len(row) != width:
                raise SpriteError(
                    path, f"frame {fi} row {ri} length {len(row)}, expected {width}: {row!r}"
                )
            bad = [c for c in row if c not in allowed_chars]
            if bad:
                raise SpriteError(
                    path,
                    f"frame {fi} row {ri} has characters outside palette {sorted(allowed_chars)}: {bad}",
                )

    frame_ms = sprite.get("frame_ms", 100)
    if not isinstance(frame_ms, int) or frame_ms < 1:
        raise SpriteError(path, f"frame_ms must be a positive integer, got {frame_ms!r}")

    loop = sprite.get("loop", True)
    if not isinstance(loop, bool):
        raise SpriteError(path, f"loop must be boolean, got {loop!r}")


# ---------------------------------------------------------------------------

# ---------------------------------------------------------------------------
# PNG preview (minimal writer, no Pillow needed)
# ---------------------------------------------------------------------------

def _rgb565_to_rgb(v: int) -> tuple[int, int, int]:
    r, g, b = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
    return (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)


def _png_chunk(tag: bytes, data: bytes) -> bytes:
    body = tag + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def render_png(sprite: dict[str, Any], out_path: Path, bg: tuple[int, int, int] = (26, 20, 62)) -> None:
    """First frame at the sprite's own scale, transparent pixels over `bg`."""
    w, h, sc = sprite["width"], sprite["height"], sprite["scale"]
    rgb = {k: _rgb565_to_rgb(COLORS[v][1]) for k, v in sprite["palette"].items()}
    raw = bytearray()
    for row in sprite["frames"][0]:
        line = bytearray()
        for c in row:
            line += bytes(rgb.get(c, bg)) * sc
        for _ in range(sc):
            raw.append(0)  # filter: None
            raw += line
    png = b"\x89PNG\r\n\x1a\n"
    png += _png_chunk(b"IHDR", struct.pack(">IIBBBBB", w * sc, h * sc, 8, 2, 0, 0, 0))  # 8-bit RGB
    png += _png_chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += _png_chunk(b"IEND", b"")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(png)


def c_quote(s: str) -> str:
    """JSON strings are safe to drop straight into C literals."""
    return json.dumps(s)


def emit_sprite(sprite: dict[str, Any], out) -> None:
    name = sprite["name"]
    w, h = sprite["width"], sprite["height"]
    palette = sprite["palette"]
    frames = sprite["frames"]
    chars = list(palette.keys())

    out.write(f"\n/* ---- {name} ------------------------------------------------- */\n")
    out.write(f"static const char {name}_key[] = {c_quote(''.join(chars))};\n")
    out.write(f"static const uint16_t {name}_palette[] = {{\n")
    for c in chars:
        out.write(f"    {COLORS[palette[c]][0]}, /* {c} = {palette[c]} */\n")
    out.write("};\n\n")

    for fi, frame in enumerate(frames):
        out.write(f"static const char *const {name}_f{fi}_rows[] = {{\n")
        for row in frame:
            out.write(f"    {c_quote(row)},\n")
        out.write("};\n")

    out.write(f"\nstatic const sprite_t {name}_frames[] = {{\n")
    for fi in range(len(frames)):
        out.write(
            f"    {{ .width = {w}, .height = {h}, "
            f".key = {name}_key, .palette = {name}_palette, "
            f".rows = {name}_f{fi}_rows }},\n"
        )
    out.write("};\n")

    frame_ms = sprite.get("frame_ms", 100)
    loop_c = "true" if sprite.get("loop", True) else "false"
    out.write(
        f"const anim_t {name}_anim = {{\n"
        f"    .frames = {name}_frames,\n"
        f"    .count = {len(frames)},\n"
        f"    .frame_ms = {frame_ms},\n"
        f"    .loop = {loop_c},\n"
        f"}};\n"
    )
    if len(frames) == 1:
        out.write(f"const sprite_t {name}_sprite = {name}_frames[0];\n")


def emit_header(sprites: list[dict[str, Any]], out) -> None:
    out.write(
        "/* Generated by tools/art/compile.py — do not edit. */\n"
        "#pragma once\n\n"
        "#include \"display.h\"\n\n"
    )
    for s in sprites:
        name = s["name"]
        upper = name.upper()
        out.write(f"#define {upper}_W     {s['width']}\n")
        out.write(f"#define {upper}_H     {s['height']}\n")
        out.write(f"#define {upper}_SCALE {s['scale']}\n")
        out.write(f"extern const anim_t {name}_anim;\n")
        if len(s["frames"]) == 1:
            out.write(f"extern const sprite_t {name}_sprite;\n")
        out.write("\n")
    out.write(
        "/* Look up a sprite's first frame by its JSON name (e.g. \"icon_airtag\").\n"
        " * Returns NULL if there is no such sprite. */\n"
        "const sprite_t *art_find(const char *name);\n"
    )


def emit_source(sprites: list[dict[str, Any]], out) -> None:
    out.write(
        "/* Generated by tools/art/compile.py — do not edit. */\n"
        "#include \"art.gen.h\"\n\n"
        "#include <string.h>\n"
    )
    for s in sprites:
        emit_sprite(s, out)
    out.write("\nconst sprite_t *art_find(const char *name)\n{\n")
    out.write("    static const struct {\n        const char *name;\n        const sprite_t *sprite;\n    } table[] = {\n")
    for s in sprites:
        out.write(f"        {{{c_quote(s['name'])}, &{s['name']}_frames[0]}},\n")
    out.write("    };\n")
    out.write("    for (size_t i = 0; name && i < sizeof(table) / sizeof(table[0]); i++)\n")
    out.write("        if (strcmp(table[i].name, name) == 0)\n            return table[i].sprite;\n")
    out.write("    return NULL;\n}\n")


# ---------------------------------------------------------------------------

def main() -> int:
    repo = Path(__file__).resolve().parents[2]
    art_dir = repo / "art"
    out_dir = repo / "components" / "ui"
    if not art_dir.exists():
        print(f"error: {art_dir} does not exist", file=sys.stderr)
        return 1

    sprites: list[dict[str, Any]] = []
    seen_names: set[str] = set()
    for path in sorted(art_dir.glob("*.json")):
        with open(path, encoding="utf-8") as f:
            sprite = json.load(f)
        validate(sprite, path)
        if sprite["name"] in seen_names:
            raise SpriteError(path, f"duplicate sprite name {sprite['name']!r}")
        seen_names.add(sprite["name"])
        sprites.append(sprite)

    with open(out_dir / "art.gen.h", "w", encoding="utf-8") as f:
        emit_header(sprites, f)
    with open(out_dir / "art.gen.c", "w", encoding="utf-8") as f:
        emit_source(sprites, f)

    # Match the repo's clang-format pre-commit hook so regenerating
    # doesn't produce formatting churn. Skipped if clang-format is absent.
    clang_format = shutil.which("clang-format")
    if clang_format:
        subprocess.run([clang_format, "-i", str(out_dir / "art.gen.h"), str(out_dir / "art.gen.c")], check=True)

    preview_dir = repo / "build" / "art-preview"
    for sprite in sprites:
        render_png(sprite, preview_dir / f"{sprite['name']}.png")

    print(f"[art] compiled {len(sprites)} sprite(s): {[s['name'] for s in sprites]}")
    print(f"[art] previews in {preview_dir.relative_to(repo)}/")
    return 0


if __name__ == "__main__":
    sys.exit(main())
