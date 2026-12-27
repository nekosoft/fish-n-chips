#include "classifier.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h> /* off_t, used transitively by <regex.h> on this toolchain */
#include <regex.h>

#include "esp_log.h"

static const char *TAG = "classifier";

/* BLE advertising data types (Bluetooth Core Spec Supplement, part A).
 * Only the ones we match on. */
#define AD_TYPE_INCOMPLETE_LIST_16  0x02
#define AD_TYPE_COMPLETE_LIST_16    0x03
#define AD_TYPE_INCOMPLETE_LIST_128 0x06
#define AD_TYPE_COMPLETE_LIST_128   0x07
#define AD_TYPE_SHORTENED_NAME      0x08
#define AD_TYPE_COMPLETE_NAME       0x09
#define AD_TYPE_SERVICE_DATA_16     0x16
#define AD_TYPE_MANUFACTURER_DATA   0xFF

#define NAME_MAX_LEN 32

/* ---------------------------------------------------------------------------
 * AD structure walking
 * ------------------------------------------------------------------------- */

/* Calls `fn` for each well-formed AD field until it returns true. */
typedef bool (*ad_field_fn)(uint8_t type, const uint8_t *payload, size_t payload_len, const void *ctx);

static bool ad_any(const uint8_t *ad, size_t len, ad_field_fn fn, const void *ctx)
{
    size_t i = 0;
    while (i + 1 < len) {
        uint8_t field_len = ad[i];
        if (field_len == 0 || i + field_len >= len)
            return false;
        if (fn(ad[i + 1], &ad[i + 2], field_len - 1, ctx))
            return true;
        i += field_len + 1;
    }
    return false;
}

/* Rule data is stored as written in specs (big-endian UUIDs); the air
 * format is little-endian. */
static bool field_uuid16(uint8_t type, const uint8_t *p, size_t n, const void *ctx)
{
    const uint8_t *uuid = ctx;
    if (type == AD_TYPE_INCOMPLETE_LIST_16 || type == AD_TYPE_COMPLETE_LIST_16) {
        for (size_t j = 0; j + 2 <= n; j += 2)
            if (p[j] == uuid[1] && p[j + 1] == uuid[0])
                return true;
    } else if (type == AD_TYPE_SERVICE_DATA_16) {
        /* Service data starts with the UUID it belongs to. */
        return n >= 2 && p[0] == uuid[1] && p[1] == uuid[0];
    }
    return false;
}

static bool field_uuid128(uint8_t type, const uint8_t *p, size_t n, const void *ctx)
{
    const uint8_t *uuid = ctx;
    if (type != AD_TYPE_INCOMPLETE_LIST_128 && type != AD_TYPE_COMPLETE_LIST_128)
        return false;
    for (size_t j = 0; j + 16 <= n; j += 16) {
        bool match = true;
        for (int b = 0; b < 16 && match; b++)
            match = p[j + b] == uuid[15 - b];
        if (match)
            return true;
    }
    return false;
}

/* rule->data = UUID16 (big-endian) followed by leading service-data bytes. */
static bool field_service_data(uint8_t type, const uint8_t *p, size_t n, const void *ctx)
{
    const sig_rule_t *rule = ctx;
    size_t want = rule->data_len - 2;
    if (type != AD_TYPE_SERVICE_DATA_16 || n < 2 + want)
        return false;
    return p[0] == rule->data[1] && p[1] == rule->data[0] && memcmp(&p[2], &rule->data[2], want) == 0;
}

static bool field_manuf_prefix(uint8_t type, const uint8_t *p, size_t n, const void *ctx)
{
    const sig_rule_t *rule = ctx;
    return type == AD_TYPE_MANUFACTURER_DATA && n >= rule->data_len && memcmp(p, rule->data, rule->data_len) == 0;
}

typedef struct {
    char *out;
    size_t out_sz;
} name_ctx_t;

static bool field_name(uint8_t type, const uint8_t *p, size_t n, const void *ctx)
{
    const name_ctx_t *nc = ctx;
    if (type != AD_TYPE_COMPLETE_NAME && type != AD_TYPE_SHORTENED_NAME)
        return false;
    if (n >= nc->out_sz)
        n = nc->out_sz - 1;
    memcpy(nc->out, p, n);
    nc->out[n] = 0;
    return true;
}

/* ---------------------------------------------------------------------------
 * Regex cache: each regex rule has a slot; compiled on first use. Each slot
 * belongs to one radio, and each radio classifies from a single task (NimBLE
 * host / Wi-Fi event task), so slots are never compiled concurrently.
 * ------------------------------------------------------------------------- */

typedef enum { RE_UNTRIED = 0, RE_OK, RE_BAD } re_state_t;
static regex_t s_re[SIG_REGEX_SLOTS + 1];
static uint8_t s_re_state[SIG_REGEX_SLOTS + 1];

static bool regex_match(const sig_rule_t *rule, const char *text)
{
    int slot = rule->regex_slot;
    if (slot < 0 || slot >= SIG_REGEX_SLOTS || !rule->str)
        return false;
    if (s_re_state[slot] == RE_UNTRIED) {
        bool ok = regcomp(&s_re[slot], rule->str, REG_EXTENDED | REG_NOSUB) == 0;
        s_re_state[slot] = ok ? RE_OK : RE_BAD;
        if (!ok)
            ESP_LOGW(TAG, "regex %d does not compile: %s", slot, rule->str);
    }
    return s_re_state[slot] == RE_OK && regexec(&s_re[slot], text, 0, NULL, 0) == 0;
}

/* ---------------------------------------------------------------------------
 * Rule evaluation
 * ------------------------------------------------------------------------- */

typedef struct {
    const uint8_t *addr; /* MAC / BSSID */
    /* BLE */
    const uint8_t *ad;
    size_t ad_len;
    char name[NAME_MAX_LEN]; /* local name, "" if none */
    /* Wi-Fi */
    const char *ssid;
} subject_t;

static bool prefix_ci(const char *s, const char *prefix)
{
    for (; *prefix; s++, prefix++)
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix))
            return false;
    return true;
}

static bool rule_matches(const sig_rule_t *rule, const subject_t *sub)
{
    switch (rule->kind) {
    case SIG_RULE_SERVICE_UUID16:
        return ad_any(sub->ad, sub->ad_len, field_uuid16, rule->data);
    case SIG_RULE_SERVICE_UUID128:
        return ad_any(sub->ad, sub->ad_len, field_uuid128, rule->data);
    case SIG_RULE_SERVICE_DATA_PREFIX:
        return rule->data_len >= 2 && ad_any(sub->ad, sub->ad_len, field_service_data, rule);
    case SIG_RULE_MANUF_DATA_PREFIX:
        return ad_any(sub->ad, sub->ad_len, field_manuf_prefix, rule);
    case SIG_RULE_NAME_PREFIX:
        return rule->str && sub->name[0] && strncmp(sub->name, rule->str, strlen(rule->str)) == 0;
    case SIG_RULE_NAME_REGEX:
        return sub->name[0] && regex_match(rule, sub->name);
    case SIG_RULE_OUI:
        return rule->data_len == 3 && memcmp(sub->addr, rule->data, 3) == 0;
    case SIG_RULE_SSID_PREFIX:
        return rule->str && prefix_ci(sub->ssid, rule->str);
    case SIG_RULE_SSID_REGEX:
        return regex_match(rule, sub->ssid);
    default:
        return false;
    }
}

/* First signature (in priority order) with a matching alternative wins; its
 * confidence is the best among its alternatives that matched. */
static sig_category_t classify(sig_radio_t radio, const subject_t *sub, sig_confidence_t *conf_out,
                               sig_match_t *match_out)
{
    for (size_t i = 0; i < sig_table_count; i++) {
        const sig_entry_t *s = &sig_table[i];
        if (s->radio != radio)
            continue;
        bool hit = false;
        uint8_t best_alt = 0;
        sig_confidence_t best = SIG_CONF_LOW;
        for (uint8_t a = 0; a < s->alt_count; a++) {
            const sig_alt_t *alt = &s->alts[a];
            bool all = true;
            for (uint8_t r = 0; r < alt->rule_count && all; r++)
                all = rule_matches(&s->rules[alt->first_rule + r], sub);
            if (all && (!hit || alt->confidence > best)) {
                hit = true;
                best = alt->confidence;
                best_alt = a;
            }
        }
        if (hit) {
            if (conf_out)
                *conf_out = best;
            if (match_out)
                *match_out = (sig_match_t){.entry = (uint8_t)i, .alt = best_alt};
            return s->category;
        }
    }
    if (conf_out)
        *conf_out = SIG_CONF_LOW;
    return SIG_CAT_NONE;
}

sig_category_t classifier_ble(const uint8_t addr[6], const uint8_t *ad_data, size_t ad_len, sig_confidence_t *conf_out,
                              sig_match_t *match_out)
{
    /* NimBLE stores addresses LSB first; OUI rules are written MSB first
     * (as printed, and as Wi-Fi BSSIDs arrive). */
    uint8_t mac[6];
    for (int i = 0; i < 6; i++)
        mac[i] = addr[5 - i];
    subject_t sub = {.addr = mac, .ad = ad_data, .ad_len = ad_len, .ssid = ""};
    name_ctx_t nc = {.out = sub.name, .out_sz = sizeof(sub.name)};
    ad_any(ad_data, ad_len, field_name, &nc);
    return classify(SIG_RADIO_BLE, &sub, conf_out, match_out);
}

sig_category_t classifier_wifi(const char *ssid, const uint8_t bssid[6], sig_confidence_t *conf_out,
                               sig_match_t *match_out)
{
    subject_t sub = {.addr = bssid, .ad = NULL, .ad_len = 0, .ssid = ssid ? ssid : ""};
    return classify(SIG_RADIO_WIFI, &sub, conf_out, match_out);
}

int classifier_priority(sig_category_t cat)
{
    for (size_t i = 0; i < sig_table_count; i++)
        if (sig_table[i].category == cat)
            return sig_table[i].priority;
    return 0;
}

bool classifier_should_relabel(sig_category_t cur, sig_category_t next, uint32_t cur_age_ms)
{
    if (next == SIG_CAT_NONE || next == cur)
        return false;
    if (cur == SIG_CAT_NONE)
        return true;
    if (classifier_priority(next) > classifier_priority(cur))
        return true;
    return cur_age_ms >= CLASSIFIER_RELABEL_AFTER_MS;
}

/* ---------------------------------------------------------------------------
 * Describing a match
 * ------------------------------------------------------------------------- */

static size_t put(char *out, size_t sz, size_t at, const char *text)
{
    if (at < sz)
        snprintf(out + at, sz - at, "%s", text);
    return at + strlen(text);
}

static size_t put_hex(char *out, size_t sz, size_t at, const uint8_t *d, size_t n, const char *sep)
{
    for (size_t i = 0; i < n; i++) {
        char b[8];
        snprintf(b, sizeof(b), "%s%02X", i ? sep : "", d[i]);
        at = put(out, sz, at, b);
    }
    return at;
}

static size_t describe_rule(const sig_rule_t *r, char *out, size_t sz, size_t at, uint8_t *ad_type)
{
    uint8_t type = 0;
    switch (r->kind) {
    case SIG_RULE_SERVICE_UUID16:
        at = put(out, sz, at, "service ");
        at = put_hex(out, sz, at, r->data, r->data_len, "");
        type = AD_TYPE_COMPLETE_LIST_16;
        break;
    case SIG_RULE_SERVICE_UUID128:
        at = put(out, sz, at, "128-bit service");
        type = AD_TYPE_COMPLETE_LIST_128;
        break;
    case SIG_RULE_SERVICE_DATA_PREFIX:
        at = put(out, sz, at, "service data ");
        at = put_hex(out, sz, at, r->data, r->data_len < 2 ? r->data_len : 2, "");
        if (r->data_len > 2) {
            at = put(out, sz, at, " ");
            at = put_hex(out, sz, at, r->data + 2, r->data_len - 2, " ");
        }
        type = AD_TYPE_SERVICE_DATA_16;
        break;
    case SIG_RULE_MANUF_DATA_PREFIX:
        at = put(out, sz, at, "maker data ");
        at = put_hex(out, sz, at, r->data, r->data_len, " ");
        type = AD_TYPE_MANUFACTURER_DATA;
        break;
    case SIG_RULE_NAME_PREFIX:
    case SIG_RULE_NAME_REGEX:
        at = put(out, sz, at, r->kind == SIG_RULE_NAME_REGEX ? "name like " : "name ");
        at = put(out, sz, at, r->str ? r->str : "");
        type = AD_TYPE_COMPLETE_NAME;
        break;
    case SIG_RULE_OUI:
        at = put(out, sz, at, "address ");
        at = put_hex(out, sz, at, r->data, r->data_len, ":");
        break;
    case SIG_RULE_SSID_PREFIX:
    case SIG_RULE_SSID_REGEX:
        at = put(out, sz, at, r->kind == SIG_RULE_SSID_REGEX ? "network name like " : "network name ");
        at = put(out, sz, at, r->str ? r->str : "");
        break;
    }
    if (ad_type && !*ad_type)
        *ad_type = type;
    return at;
}

const char *classifier_describe(sig_match_t match, char *out, size_t out_sz, uint8_t *ad_type_out)
{
    if (ad_type_out)
        *ad_type_out = 0;
    if (!out || out_sz == 0)
        return out;
    out[0] = 0;
    if (match.entry >= sig_table_count || match.alt >= sig_table[match.entry].alt_count)
        return out;
    const sig_entry_t *s = &sig_table[match.entry];
    const sig_alt_t *alt = &s->alts[match.alt];
    size_t at = 0;
    for (uint8_t r = 0; r < alt->rule_count; r++) {
        if (r)
            at = put(out, out_sz, at, " + ");
        at = describe_rule(&s->rules[alt->first_rule + r], out, out_sz, at, ad_type_out);
    }
    return out;
}
