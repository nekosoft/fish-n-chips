# fish-n-chips signature schema

Device signatures live in `signatures/*.json`. One file per category.
Running `python3 tools/sigs/compile.py` validates them all and emits
`components/classifier/sigs.gen.{h,c}`, which the classifier links as-is.

A signature-generating model only needs to produce valid JSON that
matches this schema. Signatures are **public facts** (OUIs, Bluetooth
SIG service UUIDs, published SSID patterns, ASTM F3411 Remote ID
fields). Do not import proprietary or private data.

## File format

One JSON object per category file:

```json
{
  "category": "smarttag",
  "label": "SmartTag",
  "icon": "smarttag",
  "severity": "info",
  "priority": 10,
  "sources": [
    "https://bluetooth.com/specifications/assigned-numbers/"
  ],
  "notes": "Free-form caveats: why each rule, why its confidence.",
  "match": {
    "radio": "ble",
    "any_of": [
      { "service_uuid16": "FD5A", "confidence": "high" },
      { "service_uuid16": "FD59", "confidence": "low" }
    ]
  }
}
```

### Required fields

| Field | Type | Rules |
|---|---|---|
| `category` | string | lowercase `[a-z0-9_]+`. Becomes the enum tag `SIG_CAT_<UPPER>`. Must be unique across all files. |
| `label` | string | Short human-readable label displayed in the UI. Hard limit 16 chars; **keep it ≤ 10** — that's what fits a Detector HITS row on the 240 px v1.1 screen. |
| `icon` | string | Icon name: the sprite `art/icon_<icon>.json` (8×8, drawn next to the label in Detector). The compiler **fails** if that sprite doesn't exist. Existing icons: airtag, bodycam, camera, car, chipolo, drone, findmy, flock, glasses, hacktool, scooter, skimmer, smarttag, tile. (`icon_ble` / `icon_wifi` are reserved for unmatched devices in SNIFF.) |
| `severity` | string | `"info"`, `"warn"`, or `"alert"`. Drives row colour / sort priority. |
| `match.radio` | string | `"ble"` or `"wifi"`. |
| `match.any_of` | array | List of rule objects; a hit against **any** rule tags the device with this category. |

### Optional fields

| Field | Type | Notes |
|---|---|---|
| `priority` | integer | −100..100, default `0`. Signatures are tried in descending priority and the **first match wins**, so give specific signatures a higher priority than broad ones (e.g. `airtag` 10 vs `apple_findmy` 0). Ties break alphabetically. |
| `tracker` | boolean | Default `false`. `true` for location trackers (AirTag, SmartTag, Tile…): the "following you" detector watches these categories for devices that stay with you for 20+ minutes. Leave it off for broad categories that also match phones (e.g. `apple_findmy`). |
| `about` | string | One plain sentence saying what the thing is, for someone who has never heard of it. Shown on the device's detail screen. ASCII, at most 100 characters. |
| `sources` | array of strings | Public URLs we got the signature from. For auditability. |
| `notes` | string | Free-form caveats / confidence notes. |

### Alternatives (inside `any_of`)

Each entry of `any_of` is one **alternative**; the signature matches if any
alternative matches. An alternative is either:

- a **rule object**: exactly one rule key (table below), plus optional
  `confidence`, e.g. `{ "service_uuid16": "FD5A", "confidence": "high" }`
- an **`all_of` group**: ≥ 2 rule objects that must *all* match, plus optional
  `confidence` on the group (not on its members), e.g.
  `{ "all_of": [ { "oui": "AA:BB:CC" }, { "ssid_prefix": "cam" } ], "confidence": "high" }`

`confidence` is `"low"`, `"medium"` (default) or `"high"`. When a signature
matches, the classifier reports the best confidence among its alternatives
that matched; the UI marks low-confidence hits with a trailing `?`. Use
`low` for broad rules (a whole vendor's company id, a shared UUID).

### Rule keys

| Key | Radio | Value |
|---|---|---|
| `service_uuid16` | BLE | 16-bit UUID as 4 hex chars, e.g. `"FD5A"`. Matches the 16-bit service UUID lists and service-data fields. |
| `service_uuid128` | BLE | 128-bit UUID as 32 hex chars (no dashes). |
| `service_data_prefix` | BLE | 16-bit UUID (4 hex, as written in specs) followed by up to 8 bytes the service data must start with, e.g. `"FEAA41"` = UUID 0xFEAA, first data byte 0x41. |
| `manuf_data_prefix` | BLE | Hex prefix of the manufacturer-specific data field including the 2-byte company id (little-endian), e.g. `"4C001219"`. Up to 8 bytes (16 hex chars). |
| `name_prefix` | BLE | Case-sensitive prefix of the local name (complete or shortened). |
| `name_regex` | BLE | POSIX extended regex over the local name. Must start with `^`. |
| `oui` | both | 24-bit vendor OUI, dotted or colon-separated hex, e.g. `"A4:C1:38"`. Matches the first three bytes of the MAC/BSSID. |
| `ssid_prefix` | Wi-Fi | Case-insensitive prefix of the SSID. |
| `ssid_regex` | Wi-Fi | POSIX extended regex. Must start with `^`. |

Mix radios? Keep it to one radio per file; the compiler rejects rule keys whose radio doesn't match `match.radio`.

## Allowed severity values

- `"info"` — listed in SNIFF only (purple bar); never an alert
- `"warn"` — **medium** alert: in ALERT with an amber bar, amber bell, the
  character curious, the lantern a steady amber. For things that might be
  recording you but are ordinary (home cameras, a Flipper)
- `"alert"` — **high** alert: red bar, red bell, the character alarmed,
  the lantern red and pulsing. For surveillance and police kit, camera
  glasses, drones

## What the compiler emits

```c
typedef enum { SIG_CAT_NONE = 0, SIG_CAT_AIRTAG, SIG_CAT_APPLE_FINDMY, ... SIG_CAT__COUNT } sig_category_t;
typedef enum { SIG_CONF_LOW, SIG_CONF_MEDIUM, SIG_CONF_HIGH } sig_confidence_t;

extern const char *const sig_labels[SIG_CAT__COUNT];
extern const char *const sig_icons [SIG_CAT__COUNT];
extern const uint8_t     sig_severities[SIG_CAT__COUNT];
extern const sig_entry_t sig_table[];   /* sorted by descending priority */
extern const size_t      sig_table_count;
```

Category enum values stay alphabetical (stable); only `sig_table` is in
priority order. `classifier_ble()` / `classifier_wifi()` return the first
matching `SIG_CAT_<name>` (or `SIG_CAT_NONE`) and optionally its confidence.
Regex rules are compiled once on first use and cached.

## Example — `all_of`: vendor OUI **and** setup SSID

A camera vendor's OUI alone matches every device that vendor makes, and a
generic setup SSID alone matches lots of brands. Together they're specific.
(Illustrative values, not a real signature.)

```json
{
  "category": "example_cam",
  "label": "Example cam",
  "icon": "camera",
  "severity": "warn",
  "priority": 5,
  "match": {
    "radio": "wifi",
    "any_of": [
      { "all_of": [ { "oui": "AA:BB:CC" }, { "ssid_regex": "^IPC-[0-9A-F]{6}$" } ], "confidence": "high" },
      { "oui": "AA:BB:CC", "confidence": "low" }
    ]
  }
}
```

## Validation

The compiler fails loud on:

- Unknown fields in the JSON (typos become errors, not silent)
- Duplicate `category` across files
- Unknown `severity`
- Non-hex content in UUIDs or manufacturer data
- UUID length ≠ 4 (uuid16) or 32 (uuid128)
- OUI not 3 bytes
- Empty `any_of`, or an `all_of` with fewer than 2 rules
- Rules whose kind doesn't match the declared `radio`
- Unknown `confidence`, or `priority` outside −100..100
- Regexes that don't compile or aren't anchored with `^`
