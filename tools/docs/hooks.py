"""MkDocs hook: fill docs/signatures/catalogue.md from signatures/*.json.

The page contains the marker line below; it is replaced at build time, so the
catalogue on the site can't drift from what the firmware is compiled with.
"""

from __future__ import annotations

import json
from pathlib import Path

MARKER = "<!-- CATALOGUE -->"
ROOT = Path(__file__).resolve().parents[2]

SEVERITY_ORDER = {"alert": 0, "warn": 1, "info": 2}
SEVERITY_TITLE = {
    "alert": "Alert",
    "warn": "Warn",
    "info": "Info",
}
SEVERITY_BLURB = {
    "alert": "Shown in ALERT while nearby; the cat trembles when one first appears.",
    "warn": "Shown in ALERT while nearby; the cat trembles when one first appears.",
    "info": "Listed in SNIFF only. Trackers among them alert through the Following detector.",
}
RADIO = {"ble": "Bluetooth LE", "wifi": "Wi-Fi"}


def _cell(text: str) -> str:
    return str(text).replace("|", "\\|").replace("\n", " ")


def _rule(alt: dict) -> str:
    """One alternative of any_of, as short text."""
    if "all_of" in alt:
        return " **and** ".join(_rule(a) for a in alt["all_of"])
    parts = [f"{k} `{v}`" for k, v in alt.items() if k != "confidence"]
    text = ", ".join(parts)
    conf = alt.get("confidence")
    return f"{text} ({conf})" if conf else text


def _load() -> list[dict]:
    sigs = []
    for path in sorted((ROOT / "signatures").glob("*.json")):
        sig = json.loads(path.read_text(encoding="utf-8"))
        sig["_file"] = path.name
        sigs.append(sig)
    return sigs


def _render() -> str:
    sigs = _load()
    out: list[str] = []
    n_ble = sum(1 for s in sigs if s["match"]["radio"] == "ble")
    out.append(
        f"**{len(sigs)} signatures**: {n_ble} Bluetooth LE, {len(sigs) - n_ble} Wi-Fi. "
        "Generated from `signatures/*.json` when this site is built.\n"
    )

    # Summary tables, most serious first.
    for sev in sorted(SEVERITY_ORDER, key=SEVERITY_ORDER.get):
        group = [s for s in sigs if s["severity"] == sev]
        if not group:
            continue
        out.append(f"## {SEVERITY_TITLE[sev]} ({len(group)})\n")
        out.append(SEVERITY_BLURB[sev] + "\n")
        out.append("| On screen | Radio | Tracker | Matched by | File |")
        out.append("|---|---|---|---|---|")
        for s in sorted(group, key=lambda s: (s["match"]["radio"], s["label"].lower())):
            rules = "<br>".join(_cell(_rule(a)) for a in s["match"]["any_of"])
            out.append(
                f"| [{_cell(s['label'])}](#{s['category']}) | {RADIO[s['match']['radio']]} | "
                f"{'yes' if s.get('tracker') else ''} | {rules} | `{s['_file']}` |"
            )
        out.append("")

    # Notes and sources per signature.
    out.append("## Notes and sources\n")
    for s in sorted(sigs, key=lambda s: s["label"].lower()):
        out.append(f"### {s['label']} {{ #{s['category']} }}\n")
        out.append(
            f"`{s['_file']}` · {RADIO[s['match']['radio']]} · severity **{s['severity']}** · "
            f"priority {s.get('priority', 0)} · icon `{s['icon']}`\n"
        )
        if s.get("about"):
            out.append(f"**{s['about']}**\n")
        if s.get("notes"):
            out.append(s["notes"] + "\n")
        if s.get("sources"):
            out.append("Sources:\n")
            out.extend(f"- {src}" for src in s["sources"])
            out.append("")
    return "\n".join(out)


def on_page_markdown(markdown: str, page, config, files) -> str:
    if MARKER in markdown:
        return markdown.replace(MARKER, _render())
    return markdown
