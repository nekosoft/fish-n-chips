#!/usr/bin/env python3
"""Is the pinned PlatformIO platform behind its upstream releases?

The firmware's real dependencies (ESP-IDF, NimBLE, the toolchain) all come
from one pin in platformio.ini:

    platform = https://github.com/pioarduino/platform-espressif32.git#<tag>

No dependency scanner reads that, so this script does: it compares the tag
with the releases of that repository and reports

  * a newer release in the same series (same first number, e.g. 55.x:
    the same ESP-IDF minor version, normally a safe bump), and
  * a newer series (e.g. 61.x: a new ESP-IDF version, a migration).

It says that something newer exists, not whether it fixes a vulnerability:
read the release notes.

Usage:
    platform_watch.py [--ini platformio.ini] [--releases releases.json]
                      [--body-file out.md]

Without --releases it asks the GitHub API (set GITHUB_TOKEN to avoid rate
limits). Exit status: 0 up to date, 10 behind, 1 error. When behind and
$GITHUB_OUTPUT is set, writes `behind=true` and `title=...` to it.
"""
import argparse
import json
import os
import re
import sys
import urllib.request

PIN_RE = re.compile(r"^\s*platform\s*=\s*https://github\.com/([\w.-]+/[\w.-]+?)(?:\.git)?#(\S+)\s*$", re.M)


def version_key(tag):
    """'55.03.312-1' -> (55, 3, 312, 1). Non-numeric parts are ignored."""
    return tuple(int(p) for p in re.split(r"[.\-]", tag) if p.isdigit())


def read_pin(ini_path):
    with open(ini_path, encoding="utf-8") as f:
        m = PIN_RE.search(f.read())
    if not m:
        raise SystemExit(f"{ini_path}: no 'platform = https://github.com/<owner>/<repo>.git#<tag>' line")
    return m.group(1), m.group(2)


def fetch_releases(repo):
    req = urllib.request.Request(
        f"https://api.github.com/repos/{repo}/releases?per_page=50",
        headers={"Accept": "application/vnd.github+json", "User-Agent": "platform-watch"},
    )
    token = os.environ.get("GITHUB_TOKEN")
    if token:
        req.add_header("Authorization", f"Bearer {token}")
    with urllib.request.urlopen(req, timeout=30) as r:  # nosec B310: fixed https URL
        return json.load(r)


def compare(pinned, releases):
    """Returns (newer_same_series, newer_series), each a release dict or None."""
    pin = version_key(pinned)
    stable = [r for r in releases if not r.get("prerelease") and not r.get("draft") and version_key(r["tag_name"])]
    stable.sort(key=lambda r: version_key(r["tag_name"]), reverse=True)
    same = next((r for r in stable if version_key(r["tag_name"])[0] == pin[0]), None)
    other = next((r for r in stable if version_key(r["tag_name"])[0] > pin[0]), None)
    if same and version_key(same["tag_name"]) <= pin:
        same = None
    return same, other


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--ini", default="platformio.ini")
    ap.add_argument("--releases", help="read releases from this JSON file instead of the API")
    ap.add_argument("--body-file", help="write the report (Markdown) here")
    args = ap.parse_args()

    repo, pinned = read_pin(args.ini)
    if args.releases:
        with open(args.releases, encoding="utf-8") as f:
            releases = json.load(f)
    else:
        releases = fetch_releases(repo)
    same, other = compare(pinned, releases)

    if not same and not other:
        print(f"{repo} is up to date at {pinned}")
        return 0

    lines = [f"`platformio.ini` pins `{repo}` at **{pinned}**.", ""]
    if same:
        lines += [
            f"- **{same['tag_name']}** is a newer release in the same series "
            f"({same.get('published_at', '')[:10]}): {same.get('html_url', '')}",
            "  Usually a safe bump: same ESP-IDF minor version, with fixes.",
        ]
    if other:
        lines += [
            f"- **{other['tag_name']}** is a newer series "
            f"({other.get('published_at', '')[:10]}): {other.get('html_url', '')}",
            "  A new ESP-IDF version: expect a migration, not a drop-in bump.",
        ]
    lines += [
        "",
        "This only says that something newer exists. Read the release notes for",
        "security fixes, then bump the tag in `platformio.ini`, delete the",
        "generated `sdkconfig.tdisplay*` files (not the `sdkconfig.defaults*`",
        "ones), build both boards and flash one.",
        "",
        "_Kept up to date weekly by the platform watch workflow, which closes it once the pin catches up._",
    ]
    body = "\n".join(lines) + "\n"
    print(body)
    if args.body_file:
        with open(args.body_file, "w", encoding="utf-8") as f:
            f.write(body)
    out = os.environ.get("GITHUB_OUTPUT")
    if out:
        with open(out, "a", encoding="utf-8") as f:
            f.write("behind=true\n")
            f.write(f"title=Firmware platform is behind upstream (pinned {pinned})\n")
    return 10


if __name__ == "__main__":
    sys.exit(main())
