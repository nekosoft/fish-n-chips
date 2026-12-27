#!/usr/bin/env python3
"""Merge each board's build into one image that flashes at 0x0.

    python3 tools/pio/release_images.py OUT_DIR [--expect v0.1.0]

Run after `pio run`. Each board's bootloader, partition table and app go
at the offsets ESP-IDF wrote to flasher_args.json, with the gaps 0xFF (so
the settings area is blank: flashing an image also clears old settings).
The result matches `esptool merge-bin`. With --expect, it stops unless
every image carries that version, so a stale build can't be released.
Writes SHA256SUMS next to the images.
"""

import argparse
import hashlib
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BOARDS = {"tdisplay_s3": "tdisplay-s3", "tdisplay": "tdisplay-v1.1"}  # env -> file name
# flasher_args.json gives the offsets; PlatformIO names the files its own way.
PIO_FILES = {"bootloader": "bootloader.bin", "partition-table": "partitions.bin", "app": "firmware.bin"}


def merge(build: Path) -> bytes:
    args = json.loads((build / "flasher_args.json").read_text())
    parts = sorted((int(args[role]["offset"], 16), (build / f).read_bytes()) for role, f in PIO_FILES.items())
    image = bytearray()
    for off, data in parts:
        if off < len(image):
            sys.exit(f"{build}: overlapping parts at {off:#x}")
        image += b"\xff" * (off - len(image)) + data
    return bytes(image)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("out", type=Path)
    ap.add_argument("--expect", help="version every image must carry, e.g. v0.1.0")
    a = ap.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    sums = []
    for env, name in BOARDS.items():
        image = merge(ROOT / ".pio" / "build" / env)
        if a.expect and b"\0" + a.expect.encode() + b"\0" not in image:
            sys.exit(f"{env}: the build doesn't say {a.expect}; is it stale or untagged?")
        fname = f"fish-n-chips-{a.expect or 'dev'}-{name}.bin"
        (a.out / fname).write_bytes(image)
        sums.append(f"{hashlib.sha256(image).hexdigest()}  {fname}")
        print(f"{fname}: {len(image)} bytes")
    (a.out / "SHA256SUMS").write_text("\n".join(sums) + "\n")


if __name__ == "__main__":
    main()
