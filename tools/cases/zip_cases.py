#!/usr/bin/env python3
"""Zip each printable case in cases/ for the GitHub release.

    python3 tools/cases/zip_cases.py OUT_DIR

One zip per case folder (any folder under cases/ with a lid.stl), named
after its path, e.g. cases/t-display-s3-touch/bubble ->
fish-n-chips-case-t-display-s3-touch-bubble.zip and
cases/named/t-display-s3-1.9in/toby -> fish-n-chips-case-t-display-s3-1.9in-toby.zip.
Each zip holds the folder's STLs (colour parts + one-colour/) and the
printing guide (cases/README.md) as README.md. No version in the names,
so .../releases/latest/download/<name>.zip always points at the newest.
File dates are fixed, so the same STLs give the same zip. Appends the zips'
hashes to OUT_DIR/SHA256SUMS if it exists (run after release_images.py).
"""

import hashlib
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CASES = ROOT / "cases"
DATE = (2026, 1, 1, 0, 0, 0)


def add(z: zipfile.ZipFile, src: Path, name: str) -> None:
    info = zipfile.ZipInfo(name, DATE)
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = 0o644 << 16
    z.writestr(info, src.read_bytes(), compresslevel=9)


def main() -> None:
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    made = []
    for lid in sorted(CASES.rglob("lid.stl")):
        case = lid.parent
        if case.name == "one-colour":
            continue
        parts = [p for p in case.relative_to(CASES).parts if p != "named"]
        name = "fish-n-chips-case-" + "-".join(parts) + ".zip"
        stls = sorted(case.rglob("*.stl"))
        with zipfile.ZipFile(out / name, "w") as z:
            add(z, CASES / "README.md", "README.md")
            for stl in stls:
                add(z, stl, stl.relative_to(case).as_posix())
        made.append(out / name)
        print(f"{name}: {len(stls)} STLs, {(out / name).stat().st_size / 1e6:.1f} MB")
    if not made:
        sys.exit("no cases found under cases/")
    sums = out / "SHA256SUMS"
    if sums.exists():
        lines = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}" for p in made]
        sums.write_text(sums.read_text() + "\n".join(lines) + "\n")


if __name__ == "__main__":
    main()
