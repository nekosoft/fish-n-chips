#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "sigs.gen.h"

/* Which signature, and which of its alternatives, matched: enough to say
 * why a device got its label. Only meaningful with a category != NONE. */
typedef struct {
    uint8_t entry; /* index into sig_table */
    uint8_t alt;   /* index into that entry's alts */
} sig_match_t;

/* Classify a BLE advertiser against the signature table.
 * `ad_data` is the raw BLE advertising data (TLV format), `ad_len` its length.
 * `addr` is the 6-byte address as NimBLE stores it (ble_addr_t.val: least
 * significant byte first). Returns SIG_CAT_NONE if nothing matched.
 * Signatures are tried in priority order; the first match wins.
 * `conf_out` (optional) receives the best confidence among the matching
 * signature's alternatives; `match_out` (optional) which one that was. */
sig_category_t classifier_ble(const uint8_t addr[6], const uint8_t *ad_data, size_t ad_len, sig_confidence_t *conf_out,
                              sig_match_t *match_out);

/* The rule(s) behind a match as short text, e.g. "service data FD5A 13" or
 * "address B4:1E:52 + network name Flock-". `ad_type_out` (optional) gets
 * the BLE advertising-data type the first rule reads (0x16 service data,
 * 0xFF maker data, 0x03 service list, 0x09 name), or 0 if it reads none.
 * Pure formatting from the table: safe from any task. Returns `out`. */
const char *classifier_describe(sig_match_t match, char *out, size_t out_sz, uint8_t *ad_type_out);

/* A device's adverts change over time (a SmartTag leaves its owner; a phone
 * alternates between advert kinds), so every advert is classified and this
 * decides whether a device labelled `cur` becomes `next`:
 *   - never to "nothing" (an unrelated advert doesn't unlabel a device)
 *   - at once to a higher-priority signature (the more specific one)
 *   - otherwise only when `cur` hasn't matched for CLASSIFIER_RELABEL_AFTER_MS
 *     (the device really changed state, e.g. the tag is back with its owner)
 * `cur_age_ms` is the time since an advert last matched `cur`. */
#define CLASSIFIER_RELABEL_AFTER_MS 30000u
bool classifier_should_relabel(sig_category_t cur, sig_category_t next, uint32_t cur_age_ms);

/* Priority of the signature behind a category (0 for SIG_CAT_NONE). */
int classifier_priority(sig_category_t cat);

/* Classify a Wi-Fi AP by SSID (NUL-terminated) and BSSID (6 bytes). */
sig_category_t classifier_wifi(const char *ssid, const uint8_t bssid[6], sig_confidence_t *conf_out,
                               sig_match_t *match_out);
