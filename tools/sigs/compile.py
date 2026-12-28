#!/usr/bin/env python3
"""Compile JSON signature files into a C lookup table.

Reads  signatures/*.json
Writes components/classifier/sigs.gen.{h,c} and signatures/README.md

Schema is specified in tools/sigs/schema.md. The compiler fails loudly
on any violation of that schema — unknown fields, duplicate categories,
non-hex UUIDs, etc.

Matching model (implemented in components/classifier/classifier.c):
  * The table is emitted in descending `priority` order (ties by category);
    the classifier returns the FIRST signature that matches, so a specific
    signature (e.g. "AirTag, separated") beats a broad one ("Apple Find My").
  * Within a signature, `any_of` lists alternatives. An alternative is a
    single rule, or an {"all_of": [...]} group whose rules must all match.
  * Each alternative has a confidence (low / medium / high, default medium).
    The classifier reports the best confidence among the alternatives that
    matched.
"""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

import catalogue  # tools/sigs/catalogue.py: signatures/README.md and details.md

CATEGORY_RE = re.compile(r"^[a-z][a-z0-9_]*$")
HEX_RE = re.compile(r"^[0-9A-Fa-f]+$")
OUI_RE = re.compile(r"^([0-9A-Fa-f]{2})[:\-]?([0-9A-Fa-f]{2})[:\-]?([0-9A-Fa-f]{2})$")

SEVERITIES = {"info": 0, "warn": 1, "alert": 2}
CONFIDENCES = {"low": 0, "medium": 1, "high": 2}
DEFAULT_CONFIDENCE = "medium"
PRIORITY_RANGE = (-100, 100)

ALLOWED_TOP_FIELDS = {"category", "label", "about", "icon", "severity", "priority", "tracker", "sources", "notes", "match"}
ABOUT_MAX = 100  # characters: three lines of small text on the 240 px screen
ALLOWED_MATCH_FIELDS = {"radio", "any_of"}

RULE_KEYS = {
    "service_uuid16": {"ble"},
    "service_uuid128": {"ble"},
    "service_data_prefix": {"ble"},
    "manuf_data_prefix": {"ble"},
    "name_prefix": {"ble"},
    "name_regex": {"ble"},
    "oui": {"ble", "wifi"},
    "ssid_prefix": {"wifi"},
    "ssid_regex": {"wifi"},
}
REGEX_KEYS = {"name_regex", "ssid_regex"}
STRING_KEYS = {"name_prefix", "ssid_prefix"} | REGEX_KEYS

MAX_DATA_BYTES = 16  # size of sig_rule_t.data


class SigError(SystemExit):
    def __init__(self, path: Path, msg: str):
        super().__init__(f"[sigs] {path.name}: {msg}")


def check_unknown_fields(obj: dict, allowed: set, path: Path, where: str) -> None:
    extra = set(obj.keys()) - allowed
    if extra:
        raise SigError(path, f"unknown fields in {where}: {sorted(extra)}")


def check_hex(path: Path, key: str, value: Any, min_bytes: int, max_bytes: int) -> None:
    if not isinstance(value, str) or not HEX_RE.match(value) or len(value) % 2:
        raise SigError(path, f"{key} must be an even-length hex string, got {value!r}")
    n = len(value) // 2
    if not (min_bytes <= n <= max_bytes):
        raise SigError(path, f"{key} must be {min_bytes}..{max_bytes} bytes, got {n}")


def validate_confidence(obj: dict, path: Path) -> str:
    conf = obj.get("confidence", DEFAULT_CONFIDENCE)
    if conf not in CONFIDENCES:
        raise SigError(path, f"confidence must be one of {sorted(CONFIDENCES)}, got {conf!r}")
    return conf


def validate_rule(rule: Any, radio: str, path: Path, allow_confidence: bool = True) -> tuple[str, Any]:
    """A single rule: exactly one rule key, plus optional `confidence`."""
    if not isinstance(rule, dict):
        raise SigError(path, f"rule must be an object, got {type(rule).__name__}")
    keys = set(rule) - ({"confidence"} if allow_confidence else set())
    if len(keys) != 1:
        raise SigError(path, f"rule must have exactly one rule key, got {sorted(rule.keys())}")
    key = next(iter(keys))
    value = rule[key]
    if key not in RULE_KEYS:
        raise SigError(path, f"unknown rule key {key!r}. Allowed: {sorted(RULE_KEYS)}")
    if radio not in RULE_KEYS[key]:
        raise SigError(
            path, f"rule key {key!r} not allowed for radio {radio!r} (ok for: {sorted(RULE_KEYS[key])})"
        )

    if key == "service_uuid16":
        check_hex(path, key, value, 2, 2)
    elif key == "service_uuid128":
        check_hex(path, key, value, 16, 16)
    elif key == "service_data_prefix":
        # 16-bit UUID (big-endian, as written in specs) + up to 8 leading data bytes.
        check_hex(path, key, value, 2, 10)
    elif key == "manuf_data_prefix":
        check_hex(path, key, value, 1, 8)
    elif key in ("name_prefix", "ssid_prefix"):
        if not isinstance(value, str) or not (0 < len(value) <= 24):
            raise SigError(path, f"{key} must be a 1..24 char string")
    elif key == "oui":
        if not isinstance(value, str) or not OUI_RE.match(value):
            raise SigError(path, f"oui must be 3 bytes (e.g. 'A4:C1:38'), got {value!r}")
    elif key in REGEX_KEYS:
        if not isinstance(value, str) or len(value) == 0:
            raise SigError(path, f"{key} must be a non-empty string")
        if not value.startswith("^"):
            raise SigError(path, f"{key} {value!r} must be anchored with '^' to avoid false positives")
        try:
            re.compile(value)
        except re.error as e:
            raise SigError(path, f"{key} is not a valid regex: {e}")

    return key, value


def parse_alternatives(sig: dict, path: Path) -> list[dict]:
    """Flatten match.any_of into [{"rules": [(key, value), ...], "confidence": str}]."""
    radio = sig["match"]["radio"]
    alts = []
    for alt in sig["match"]["any_of"]:
        if isinstance(alt, dict) and "all_of" in alt:
            check_unknown_fields(alt, {"all_of", "confidence"}, path, "all_of group")
            group = alt["all_of"]
            if not isinstance(group, list) or len(group) < 2:
                raise SigError(path, "all_of must be a list of at least 2 rules")
            rules = [validate_rule(r, radio, path, allow_confidence=False) for r in group]
            alts.append({"rules": rules, "confidence": validate_confidence(alt, path)})
        else:
            alts.append({"rules": [validate_rule(alt, radio, path)], "confidence": validate_confidence(alt, path)})
    return alts


def validate(sig: dict, path: Path) -> None:
    check_unknown_fields(sig, ALLOWED_TOP_FIELDS, path, "root")
    for field in ("category", "label", "icon", "severity", "match"):
        if field not in sig:
            raise SigError(path, f"missing required field {field!r}")

    cat = sig["category"]
    if not isinstance(cat, str) or not CATEGORY_RE.match(cat):
        raise SigError(path, f"bad category {cat!r}, must match ^[a-z][a-z0-9_]*$")

    for s in ("label", "icon"):
        if not isinstance(sig[s], str) or not sig[s]:
            raise SigError(path, f"{s} must be a non-empty string")
    if len(sig["label"]) > 16:
        raise SigError(path, f"label '{sig['label']}' exceeds 16 chars")

    about = sig.get("about", "")
    if not isinstance(about, str) or len(about) > ABOUT_MAX or not about.isascii():
        raise SigError(path, f"about must be plain ASCII text of at most {ABOUT_MAX} characters")

    if sig["severity"] not in SEVERITIES:
        raise SigError(path, f"severity must be one of {sorted(SEVERITIES)}")

    if not isinstance(sig.get("tracker", False), bool):
        raise SigError(path, "tracker must be true or false")

    prio = sig.get("priority", 0)
    if not isinstance(prio, int) or isinstance(prio, bool) or not (PRIORITY_RANGE[0] <= prio <= PRIORITY_RANGE[1]):
        raise SigError(path, f"priority must be an integer in {PRIORITY_RANGE}, got {prio!r}")

    match = sig["match"]
    check_unknown_fields(match, ALLOWED_MATCH_FIELDS, path, "match")
    if match.get("radio") not in ("ble", "wifi"):
        raise SigError(path, f"match.radio must be 'ble' or 'wifi', got {match.get('radio')!r}")
    if not isinstance(match.get("any_of"), list) or not match["any_of"]:
        raise SigError(path, "match.any_of must be a non-empty list")
    sig["_alts"] = parse_alternatives(sig, path)


# ---------------------------------------------------------------------------
# C emitters
# ---------------------------------------------------------------------------

def hex_to_c_array(hex_str: str) -> tuple[str, int]:
    data = bytes.fromhex(hex_str)
    body = ", ".join(f"0x{b:02X}" for b in data)
    return "{" + body + "}", len(data)


def c_literal(s: str) -> str:
    return json.dumps(s)


RULE_ENUM = {
    "service_uuid16": "SIG_RULE_SERVICE_UUID16",
    "service_uuid128": "SIG_RULE_SERVICE_UUID128",
    "service_data_prefix": "SIG_RULE_SERVICE_DATA_PREFIX",
    "manuf_data_prefix": "SIG_RULE_MANUF_DATA_PREFIX",
    "name_prefix": "SIG_RULE_NAME_PREFIX",
    "name_regex": "SIG_RULE_NAME_REGEX",
    "oui": "SIG_RULE_OUI",
    "ssid_prefix": "SIG_RULE_SSID_PREFIX",
    "ssid_regex": "SIG_RULE_SSID_REGEX",
}


def emit_header(cats: list[str], regex_slots: int, out) -> None:
    out.write(
        "/* Generated by tools/sigs/compile.py — do not edit. */\n"
        "#pragma once\n\n"
        "#include <stdint.h>\n"
        "#include <stddef.h>\n\n"
        "typedef enum {\n"
        "    SIG_CAT_NONE = 0,\n"
    )
    for c in cats:
        out.write(f"    SIG_CAT_{c.upper()},\n")
    out.write("    SIG_CAT__COUNT\n} sig_category_t;\n\n")

    out.write("typedef enum { SIG_RADIO_BLE = 0, SIG_RADIO_WIFI = 1 } sig_radio_t;\n\n")
    out.write("typedef enum { SIG_CONF_LOW = 0, SIG_CONF_MEDIUM = 1, SIG_CONF_HIGH = 2 } sig_confidence_t;\n\n")
    out.write("typedef enum {\n")
    for i, name in enumerate(RULE_ENUM.values()):
        out.write(f"    {name}{' = 0' if i == 0 else ''},\n")
    out.write("} sig_rule_kind_t;\n\n")
    out.write(
        f"#define SIG_RULE_DATA_MAX {MAX_DATA_BYTES}\n"
        f"/* Number of regex rules; the classifier caches each compiled regex in its slot. */\n"
        f"#define SIG_REGEX_SLOTS {regex_slots}\n\n"
        "typedef struct {\n"
        "    sig_rule_kind_t kind;\n"
        "    uint8_t data_len;                /* bytes used in `data` */\n"
        "    uint8_t data[SIG_RULE_DATA_MAX]; /* uuid / prefix / oui bytes */\n"
        "    const char *str;                 /* NUL-terminated string for *_prefix / *_regex */\n"
        "    int8_t regex_slot;               /* index into the regex cache, -1 if not a regex */\n"
        "} sig_rule_t;\n\n"
        "/* One alternative of `any_of`: a single rule or an all_of group, i.e. the\n"
        " * contiguous run rules[first_rule .. first_rule + rule_count). */\n"
        "typedef struct {\n"
        "    uint8_t first_rule;\n"
        "    uint8_t rule_count;\n"
        "    sig_confidence_t confidence;\n"
        "} sig_alt_t;\n\n"
        "typedef struct {\n"
        "    sig_category_t category;\n"
        "    sig_radio_t radio;\n"
        "    int8_t priority;\n"
        "    const sig_rule_t *rules;\n"
        "    const sig_alt_t *alts;\n"
        "    uint8_t alt_count;\n"
        "} sig_entry_t;\n\n"
        "extern const char *const sig_labels[SIG_CAT__COUNT];\n"
        "extern const char *const sig_icons[SIG_CAT__COUNT];\n"
        "/* One plain sentence on what the thing is, for the detail screen (\"\" if none). */\n"
        "extern const char *const sig_about[SIG_CAT__COUNT];\n"
        "extern const uint8_t sig_severities[SIG_CAT__COUNT];\n"
        "/* 1 for location trackers: watched by the \"following you\" detector. */\n"
        "extern const uint8_t sig_is_tracker[SIG_CAT__COUNT];\n"
        "/* Sorted by descending priority: first match wins. */\n"
        "extern const sig_entry_t sig_table[];\n"
        "extern const size_t sig_table_count;\n"
    )


def emit_rule(key: str, value: str, slot: int, out) -> None:
    kind = RULE_ENUM[key]
    if key == "oui":
        arr, n = hex_to_c_array(re.sub(r"[^0-9A-Fa-f]", "", value))
    elif key in STRING_KEYS:
        arr, n = "{0}", 0
    else:
        arr, n = hex_to_c_array(value)
    s = c_literal(value) if key in STRING_KEYS else "NULL"
    out.write(
        f"    {{.kind = {kind}, .data_len = {n}, .data = {arr}, .str = {s}, "
        f".regex_slot = {slot}}},\n"
    )


def emit_source(sigs: list[dict], by_priority: list[dict], out) -> int:
    out.write("/* Generated by tools/sigs/compile.py — do not edit. */\n" '#include "sigs.gen.h"\n\n')

    for table, field, fmt in (
        ("const char *const sig_labels", "label", c_literal),
        ("const char *const sig_icons", "icon", c_literal),
        ("const char *const sig_about", "about", lambda v: c_literal(v or "")),
        ("const uint8_t sig_severities", "severity", lambda v: str(SEVERITIES[v])),
        ("const uint8_t sig_is_tracker", "tracker", lambda v: "1" if v else "0"),
    ):
        numeric = field in ("severity", "tracker")
        out.write(f"{table}[SIG_CAT__COUNT] = {{\n")
        out.write(f"    [SIG_CAT_NONE] = {'0' if numeric else chr(34) * 2},\n")
        for s in sigs:
            out.write(f"    [SIG_CAT_{s['category'].upper()}] = {fmt(s.get(field, False))},\n")
        out.write("};\n\n")

    slot = 0
    for s in by_priority:
        name = s["category"]
        out.write(f"/* -- {name} (priority {s.get('priority', 0)}) -- */\n")
        out.write(f"static const sig_rule_t {name}_rules[] = {{\n")
        firsts = []
        idx = 0
        for ai, alt in enumerate(s["_alts"]):
            firsts.append(idx)
            for key, value in alt["rules"]:
                emit_rule(key, value, slot if key in REGEX_KEYS else -1, out)
                if key in REGEX_KEYS:
                    slot += 1
                idx += 1
        out.write("};\n")
        out.write(f"static const sig_alt_t {name}_alts[] = {{\n")
        for ai, alt in enumerate(s["_alts"]):
            conf = f"SIG_CONF_{alt['confidence'].upper()}"
            out.write(f"    {{.first_rule = {firsts[ai]}, .rule_count = {len(alt['rules'])}, .confidence = {conf}}},\n")
        out.write("};\n\n")

    out.write("const sig_entry_t sig_table[] = {\n")
    for s in by_priority:
        name = s["category"]
        radio = "SIG_RADIO_BLE" if s["match"]["radio"] == "ble" else "SIG_RADIO_WIFI"
        out.write(
            f"    {{.category = SIG_CAT_{name.upper()}, .radio = {radio}, .priority = {s.get('priority', 0)}, "
            f".rules = {name}_rules, .alts = {name}_alts, .alt_count = {len(s['_alts'])}}},\n"
        )
    out.write("};\n")
    out.write(f"const size_t sig_table_count = {len(sigs)};\n")
    return slot


def count_regex(sigs: list[dict]) -> int:
    return sum(1 for s in sigs for a in s["_alts"] for k, _ in a["rules"] if k in REGEX_KEYS)


def main() -> int:
    repo = Path(__file__).resolve().parents[2]
    sig_dir = repo / "signatures"
    out_dir = repo / "components" / "classifier"
    if not sig_dir.exists():
        print(f"error: {sig_dir} does not exist", file=sys.stderr)
        return 1
    out_dir.mkdir(parents=True, exist_ok=True)

    sigs: list[dict] = []
    seen_cats: set[str] = set()
    for path in sorted(sig_dir.glob("*.json")):
        with open(path, encoding="utf-8") as f:
            sig = json.load(f)
        validate(sig, path)
        cat = sig["category"]
        if cat in seen_cats:
            raise SigError(path, f"duplicate category {cat!r}")
        seen_cats.add(cat)
        sigs.append(sig)

    # Every signature's icon must exist as art/icon_<icon>.json (the UI draws it).
    for sig in sigs:
        if not (repo / "art" / f"icon_{sig['icon']}.json").exists():
            raise SigError(Path(f"{sig['category']}.json"), f"icon {sig['icon']!r} has no sprite: add art/icon_{sig['icon']}.json")

    sigs.sort(key=lambda s: s["category"])  # enum order: stable, alphabetical
    by_priority = sorted(sigs, key=lambda s: (-s.get("priority", 0), s["category"]))  # match order
    cats = [s["category"] for s in sigs]

    with open(out_dir / "sigs.gen.h", "w", encoding="utf-8") as f:
        emit_header(cats, count_regex(sigs), f)
    with open(out_dir / "sigs.gen.c", "w", encoding="utf-8") as f:
        emit_source(sigs, by_priority, f)

    # Match the repo's clang-format pre-commit hook so regenerating
    # doesn't produce formatting churn. Skipped if clang-format is absent.
    clang_format = shutil.which("clang-format")
    if clang_format:
        subprocess.run(
            [clang_format, "-i", str(out_dir / "sigs.gen.h"), str(out_dir / "sigs.gen.c")],
            check=True,
        )
    catalogue.main()
    order = [f"{s['category']}({s.get('priority', 0)})" for s in by_priority]
    print(f"[sigs] compiled {len(sigs)} signature(s), match order: {order}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
