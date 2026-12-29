#include "behaviour.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#ifdef BEHAVIOUR_HOST_TEST
#define LOCK()   ((void)0)
#define UNLOCK() ((void)0)
#else
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static SemaphoreHandle_t s_lock;
#define LOCK()   xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)
#endif

static const char *TAG = "behaviour";

/* ------------------------------------------------------------ following */

typedef struct {
    bool used;
    bool reported;
    uint8_t addr[6];
    sig_category_t cat;
    int8_t rssi;
    uint32_t first_ms, last_ms;
    uint32_t buckets; /* bit i: seen during [first + i*BUCKET, first + (i+1)*BUCKET) */
} follow_t;

static follow_t s_follow[BEH_FOLLOW_SLOTS];
static uint8_t s_mine[BEH_MINE_MAX][6];
static size_t s_mine_n;

static int popcount32(uint32_t v)
{
    int n = 0;
    for (; v; v &= v - 1)
        n++;
    return n;
}

static bool mine_locked(const uint8_t addr[6])
{
    for (size_t i = 0; i < s_mine_n; i++)
        if (memcmp(s_mine[i], addr, 6) == 0)
            return true;
    return false;
}

static bool is_following(const follow_t *f, uint32_t now_ms)
{
    return f->used && now_ms - f->last_ms <= BEH_FOLLOW_NEAR_MS && f->last_ms - f->first_ms >= BEH_FOLLOW_MIN_MS &&
           popcount32(f->buckets) >= BEH_FOLLOW_MIN_BUCKETS && !mine_locked(f->addr);
}

void behaviour_ble_seen(const uint8_t addr[6], sig_category_t cat, int8_t rssi, uint32_t now_ms)
{
    if (cat == SIG_CAT_NONE || cat >= SIG_CAT__COUNT || !sig_is_tracker[cat])
        return;
    LOCK();
    follow_t *f = NULL;
    for (int i = 0; i < BEH_FOLLOW_SLOTS && !f; i++)
        if (s_follow[i].used && memcmp(s_follow[i].addr, addr, 6) == 0)
            f = &s_follow[i];
    if (f && now_ms - f->last_ms > BEH_FOLLOW_GAP_MS)
        f->used = false; /* it went away; a return starts a fresh span */
    if (!f || !f->used) {
        if (!f) {
            /* Free slot, else recycle the one unseen the longest. */
            for (int i = 0; i < BEH_FOLLOW_SLOTS; i++) {
                follow_t *c = &s_follow[i];
                if (!c->used) {
                    f = c;
                    break;
                }
                if (!f || now_ms - c->last_ms > now_ms - f->last_ms)
                    f = c;
            }
        }
        memset(f, 0, sizeof(*f));
        f->used = true;
        memcpy(f->addr, addr, 6);
        f->first_ms = now_ms;
    }
    f->cat = cat;
    f->rssi = rssi;
    f->last_ms = now_ms;
    uint32_t b = (now_ms - f->first_ms) / BEH_FOLLOW_BUCKET_MS;
    f->buckets |= 1u << (b > 31 ? 31 : b);
    if (!f->reported && is_following(f, now_ms)) {
        f->reported = true;
        ESP_LOGW(TAG, "FOLLOWING: %s with you for %lu min (RSSI %d)", sig_labels[cat],
                 (unsigned long)((now_ms - f->first_ms) / 60000u), rssi);
    }
    UNLOCK();
}

/* ------------------------------------------------------------ BLE spam */

#define SPAM_RING 64

typedef enum {
    POP_APPLE_PAIR,
    POP_APPLE_ACTION,
    POP_SAMSUNG_BUDS,
    POP_SAMSUNG_WATCH,
    POP_SWIFT_PAIR,
    POP_FAST_PAIR,
    POP__COUNT
} popup_kind_t;

static const char *const s_popup_names[POP__COUNT] = {
    "Apple pairing", "Apple action", "Samsung Buds", "Samsung Watch", "Swift Pair", "Fast Pair",
};

/* One address that sent a popup-pattern advert, counted or not (so each is
 * logged once). Recycled least-recently-seen first. */
typedef struct {
    uint8_t addr[6];
    uint32_t last_ms;
    uint32_t first_ms; /* first advert that counted, if `counted` */
    int8_t rssi;       /* strongest seen */
    uint8_t kind;
    bool counted;
    bool used;
} spam_t;

static spam_t s_spam[SPAM_RING];
static uint32_t s_spam_until_ms;
static uint16_t s_spam_senders;
static bool s_spam_active;

/* Manufacturer-data / service-data prefixes of pairing-popup adverts that
 * BLE-spam tools replay (patterns as catalogued by Wall-of-Flippers and the
 * furiousMAC Continuity research). Genuine devices send these too, which is
 * why spam is about many new, close senders at once, not any single frame. */
static const struct {
    uint8_t type; /* AD type */
    uint8_t len;
    uint8_t bytes[6];
    popup_kind_t kind;
} s_popup[] = {
    {0xFF, 3, {0x4C, 0x00, 0x07}, POP_APPLE_PAIR},                      /* proximity pairing (AirPods popup) */
    {0xFF, 3, {0x4C, 0x00, 0x0F}, POP_APPLE_ACTION},                    /* nearby action (setup modals) */
    {0xFF, 6, {0x75, 0x00, 0x42, 0x09, 0x81, 0x02}, POP_SAMSUNG_BUDS},  /* Samsung Buds popup */
    {0xFF, 6, {0x75, 0x00, 0x01, 0x00, 0x02, 0x00}, POP_SAMSUNG_WATCH}, /* Samsung Watch popup */
    {0xFF, 5, {0x06, 0x00, 0x03, 0x00, 0x80}, POP_SWIFT_PAIR},          /* Microsoft Swift Pair */
    {0x16, 2, {0x2C, 0xFE}, POP_FAST_PAIR},                             /* Google Fast Pair service data */
};

/* Does a matched field ask for a popup now, or is it a device's ordinary
 * broadcast? `p` is the field after its AD type, `n` bytes. */
static bool popup_request(popup_kind_t kind, const uint8_t *p, size_t n)
{
    switch (kind) {
    case POP_APPLE_PAIR:
        /* 4C 00 07 <len> <prefix>: 0x01 is a paired device in everyday use
         * (AirPods in someone's ears); spam tools send 0x07 "new" or 0x05. */
        return n < 5 || p[4] != 0x01;
    case POP_FAST_PAIR:
        /* Discoverable (pairing mode) is the bare 3-byte model ID; anything
         * longer is the not-discoverable form every Fast Pair device sends. */
        return n == 2 + 3;
    default:
        return true;
    }
}

/* Popup kind of the advert, or -1; `*request` as popup_request(). */
static int popup_kind(const uint8_t *ad, size_t len, bool *request)
{
    size_t i = 0;
    while (i + 1 < len) {
        uint8_t field_len = ad[i];
        if (field_len == 0 || i + field_len >= len)
            return -1;
        uint8_t type = ad[i + 1];
        const uint8_t *p = &ad[i + 2];
        size_t n = field_len - 1;
        for (size_t k = 0; k < sizeof(s_popup) / sizeof(s_popup[0]); k++)
            if (s_popup[k].type == type && n >= s_popup[k].len && memcmp(p, s_popup[k].bytes, s_popup[k].len) == 0) {
                *request = popup_request(s_popup[k].kind, p, n);
                return (int)s_popup[k].kind;
            }
        i += field_len + 1;
    }
    return -1;
}

static spam_t *spam_slot(const uint8_t addr[6], uint32_t now_ms, bool *fresh)
{
    spam_t *oldest = &s_spam[0];
    for (int i = 0; i < SPAM_RING; i++) {
        if (s_spam[i].used && memcmp(s_spam[i].addr, addr, 6) == 0) {
            *fresh = false;
            return &s_spam[i];
        }
        if (oldest->used && (!s_spam[i].used || now_ms - s_spam[i].last_ms > now_ms - oldest->last_ms))
            oldest = &s_spam[i];
    }
    *fresh = true;
    memset(oldest, 0, sizeof(*oldest));
    memcpy(oldest->addr, addr, 6);
    oldest->used = true;
    oldest->rssi = INT8_MIN;
    return oldest;
}

void behaviour_ble_adv(const uint8_t addr[6], const uint8_t *ad, size_t len, int8_t rssi, uint32_t now_ms)
{
    bool request = false;
    int kind = popup_kind(ad, len, &request);
    if (kind < 0)
        return;
    bool counts = request && rssi >= BEH_SPAM_MIN_RSSI;

    LOCK();
    bool fresh;
    spam_t *slot = spam_slot(addr, now_ms, &fresh);
    slot->kind = (uint8_t)kind;
    slot->last_ms = now_ms;
    if (rssi > slot->rssi)
        slot->rssi = rssi;
    bool starts = counts && !slot->counted;
    if (starts) {
        slot->counted = true;
        slot->first_ms = now_ms;
    }
    if (fresh || starts) /* once per sender, again if it starts counting */
        ESP_LOGI(TAG, "popup %02x:%02x:%02x:%02x:%02x:%02x %s %d dBm: %s", addr[5], addr[4], addr[3], addr[2], addr[1],
                 addr[0], s_popup_names[kind], rssi,
                 counts     ? "counts"
                 : !request ? "ignored, ordinary broadcast"
                            : "ignored, too far");

    /* New senders only: a crowd's earbuds keep an address for minutes, spam
     * tools make a fresh one for every burst. */
    uint16_t senders = 0, by_kind[POP__COUNT] = {0};
    int8_t strongest = INT8_MIN;
    for (int i = 0; i < SPAM_RING; i++) {
        const spam_t *e = &s_spam[i];
        if (e->used && e->counted && now_ms - e->first_ms <= BEH_SPAM_WINDOW_MS) {
            senders++;
            by_kind[e->kind]++;
            if (e->rssi > strongest)
                strongest = e->rssi;
        }
    }
    if (s_spam_active && now_ms > s_spam_until_ms) {
        s_spam_active = false; /* previous episode is over */
        s_spam_senders = 0;
    }
    if (senders >= BEH_SPAM_MIN_SENDERS) {
        if (!s_spam_active) {
            char kinds[96];
            size_t o = 0;
            kinds[0] = '\0';
            for (int k = 0; k < POP__COUNT && o < sizeof(kinds); k++)
                if (by_kind[k])
                    o += (size_t)snprintf(kinds + o, sizeof(kinds) - o, "%s%s %u", o ? ", " : "", s_popup_names[k],
                                          by_kind[k]);
            ESP_LOGW(TAG, "BLE SPAM: %u new popup senders within %u ms (%s), strongest %d dBm", senders,
                     (unsigned)BEH_SPAM_WINDOW_MS, kinds, strongest);
        }
        s_spam_active = true;
        s_spam_until_ms = now_ms + BEH_SPAM_HOLD_MS;
        if (senders > s_spam_senders)
            s_spam_senders = senders; /* peak of this episode */
    }
    UNLOCK();
}

/* ------------------------------------------------------------ evil twin */

typedef struct {
    char ssid[33];
    bool strong;
} twin_t;

static twin_t s_twin[BEH_TWIN_MAX];
static size_t s_twin_n;
static uint32_t s_twin_ms;

static bool locally_administered(const uint8_t *bssid)
{
    return bssid[0] & 0x02;
}

static void news_scan(const beh_ap_t *aps, size_t n, uint32_t now_ms);

void behaviour_wifi_scan(const beh_ap_t *aps, size_t n, uint32_t now_ms)
{
    twin_t found[BEH_TWIN_MAX] = {0};
    size_t nf = 0;
    for (size_t i = 0; i < n && nf < BEH_TWIN_MAX; i++) {
        if (!aps[i].ssid || !aps[i].ssid[0])
            continue;
        /* Only evaluate each SSID at its first occurrence. */
        bool first = true;
        for (size_t j = 0; j < i && first; j++)
            first = !aps[j].ssid || strcmp(aps[j].ssid, aps[i].ssid) != 0;
        if (!first)
            continue;
        bool any_open = false, any_secure = false, vendor_mismatch = false;
        const uint8_t *vendor = NULL;
        for (size_t j = i; j < n; j++) {
            if (!aps[j].ssid || strcmp(aps[j].ssid, aps[i].ssid) != 0)
                continue;
            if (aps[j].open)
                any_open = true;
            else
                any_secure = true;
            if (!locally_administered(aps[j].bssid)) {
                if (!vendor)
                    vendor = aps[j].bssid;
                else if (memcmp(vendor, aps[j].bssid, 3) != 0)
                    vendor_mismatch = true;
            }
        }
        if ((any_open && any_secure) || vendor_mismatch) {
            snprintf(found[nf].ssid, sizeof(found[nf].ssid), "%s", aps[i].ssid);
            found[nf].strong = any_open && any_secure;
            nf++;
        }
    }
    LOCK();
    for (size_t k = 0; k < nf; k++) {
        bool known = false;
        for (size_t m = 0; m < s_twin_n && !known; m++)
            known = strcmp(s_twin[m].ssid, found[k].ssid) == 0 && now_ms - s_twin_ms <= BEH_TWIN_HOLD_MS;
        if (!known)
            ESP_LOGW(TAG, "EVIL TWIN%s: \"%s\" (%s)", found[k].strong ? "" : "?", found[k].ssid,
                     found[k].strong ? "open and secured" : "different vendors");
    }
    memcpy(s_twin, found, nf * sizeof(found[0]));
    s_twin_n = nf;
    s_twin_ms = now_ms;
    news_scan(aps, n, now_ms);
    UNLOCK();
}

/* ------------------------------------------------------------ Wi-Fi news */

typedef struct {
    bool used;
    uint8_t bssid[6];
    char ssid[33];
    uint32_t first_ms, last_ms;
} ap_seen_t;

static ap_seen_t s_aps[BEH_AP_MAX];
static beh_news_t s_news[BEH_NEWS_MAX];
static size_t s_news_n;

/* Called with the lock held. One piece of news per address and kind; when
 * full, the oldest makes room. */
static void news_add(beh_news_kind_t kind, const beh_ap_t *ap, uint32_t now_ms)
{
    for (size_t i = 0; i < s_news_n; i++)
        if (s_news[i].kind == kind && memcmp(s_news[i].bssid, ap->bssid, 6) == 0 &&
            now_ms - s_news[i].at_ms <= BEH_NEWS_HOLD_MS)
            return; /* still showing */
    size_t at = s_news_n < BEH_NEWS_MAX ? s_news_n++ : 0;
    if (at == 0 && s_news_n == BEH_NEWS_MAX)
        for (size_t i = 1; i < s_news_n; i++)
            if (s_news[i].at_ms - s_news[at].at_ms > 0x80000000u) /* older, wrap-safe */
                at = i;
    beh_news_t *n = &s_news[at];
    memset(n, 0, sizeof(*n));
    n->kind = kind;
    snprintf(n->ssid, sizeof(n->ssid), "%s", ap->ssid);
    memcpy(n->bssid, ap->bssid, 6);
    n->rssi = ap->rssi;
    n->channel = ap->channel;
    n->at_ms = now_ms;
    ESP_LOGI(TAG, "wifi news: %s \"%s\" %02x:%02x:%02x:%02x:%02x:%02x ch%u %d dBm",
             kind == BEH_NEWS_CLONE ? "cloned address on" : "new access point for", n->ssid, n->bssid[0], n->bssid[1],
             n->bssid[2], n->bssid[3], n->bssid[4], n->bssid[5], n->channel, n->rssi);
}

/* Called with the lock held, once per scan. */
static void news_scan(const beh_ap_t *aps, size_t n, uint32_t now_ms)
{
    /* The same address twice in one scan, on another channel or with other
     * security: copied. */
    for (size_t i = 0; i < n; i++)
        for (size_t j = i + 1; j < n; j++)
            if (memcmp(aps[i].bssid, aps[j].bssid, 6) == 0 &&
                (aps[i].channel != aps[j].channel || aps[i].open != aps[j].open))
                news_add(BEH_NEWS_CLONE, &aps[i], now_ms);

    for (int k = 0; k < BEH_AP_MAX; k++)
        if (s_aps[k].used && now_ms - s_aps[k].last_ms > BEH_AP_FORGET_MS)
            s_aps[k].used = false;

    for (size_t i = 0; i < n; i++) {
        const beh_ap_t *ap = &aps[i];
        if (!ap->ssid || !ap->ssid[0])
            continue;
        ap_seen_t *slot = NULL, *oldest = &s_aps[0];
        bool settled = false; /* another access point with this name has been around a while */
        for (int k = 0; k < BEH_AP_MAX; k++) {
            ap_seen_t *e = &s_aps[k];
            if (!e->used) {
                if (oldest->used)
                    oldest = e;
                continue;
            }
            if (memcmp(e->bssid, ap->bssid, 6) == 0)
                slot = e;
            else if (strcmp(e->ssid, ap->ssid) == 0 && now_ms - e->first_ms >= BEH_AP_SETTLE_MS)
                settled = true;
            if (oldest->used && now_ms - e->last_ms > now_ms - oldest->last_ms)
                oldest = e;
        }
        if (slot) {
            slot->last_ms = now_ms;
            continue;
        }
        memset(oldest, 0, sizeof(*oldest));
        oldest->used = true;
        memcpy(oldest->bssid, ap->bssid, 6);
        snprintf(oldest->ssid, sizeof(oldest->ssid), "%s", ap->ssid);
        oldest->first_ms = oldest->last_ms = now_ms;
        if (settled)
            news_add(BEH_NEWS_NEW_AP, ap, now_ms);
    }
}

size_t behaviour_wifi_news(beh_news_t *out, size_t max, uint32_t now_ms)
{
    size_t n = 0;
    LOCK();
    for (size_t i = 0; i < s_news_n && n < max; i++)
        if (now_ms - s_news[i].at_ms <= BEH_NEWS_HOLD_MS)
            out[n++] = s_news[i];
    UNLOCK();
    for (size_t i = 1; i < n; i++) { /* newest first */
        beh_news_t t = out[i];
        size_t j = i;
        while (j > 0 && t.at_ms - out[j - 1].at_ms < 0x80000000u && t.at_ms != out[j - 1].at_ms) {
            out[j] = out[j - 1];
            j--;
        }
        out[j] = t;
    }
    return n;
}

/* ------------------------------------------------------------ queries */

size_t behaviour_alerts(beh_alert_t *out, size_t max, uint32_t now_ms)
{
    size_t n = 0;
    LOCK();
    for (int i = 0; i < BEH_FOLLOW_SLOTS && n < max; i++) {
        const follow_t *f = &s_follow[i];
        if (!is_following(f, now_ms))
            continue;
        beh_alert_t *a = &out[n++];
        memset(a, 0, sizeof(*a));
        a->kind = BEH_ALERT_FOLLOWING;
        a->cat = f->cat;
        memcpy(a->addr, f->addr, 6);
        a->rssi = f->rssi;
        a->minutes = (uint16_t)((now_ms - f->first_ms) / 60000u);
    }
    if (s_spam_active && now_ms <= s_spam_until_ms && n < max) {
        beh_alert_t *a = &out[n++];
        memset(a, 0, sizeof(*a));
        a->kind = BEH_ALERT_BLE_SPAM;
        a->senders = s_spam_senders;
    } else if (s_spam_active && now_ms > s_spam_until_ms) {
        s_spam_active = false;
        s_spam_senders = 0;
    }
    if (now_ms - s_twin_ms <= BEH_TWIN_HOLD_MS) {
        for (int pass = 0; pass < 2; pass++) /* strong first */
            for (size_t k = 0; k < s_twin_n && n < max; k++) {
                if (s_twin[k].strong != (pass == 0))
                    continue;
                beh_alert_t *a = &out[n++];
                memset(a, 0, sizeof(*a));
                a->kind = BEH_ALERT_EVIL_TWIN;
                memcpy(a->ssid, s_twin[k].ssid, sizeof(a->ssid));
                a->strong = s_twin[k].strong;
            }
    }
    UNLOCK();
    return n;
}

/* ------------------------------------------------------------ radio off */

void behaviour_forget_ble(void)
{
    LOCK();
    memset(s_follow, 0, sizeof(s_follow));
    memset(s_spam, 0, sizeof(s_spam));
    s_spam_active = false;
    s_spam_senders = 0;
    UNLOCK();
}

void behaviour_forget_wifi(void)
{
    LOCK();
    s_twin_n = 0;
    s_news_n = 0;
    memset(s_aps, 0, sizeof(s_aps));
    UNLOCK();
}

/* ------------------------------------------------------------ mine */

void behaviour_set_mine(const uint8_t (*addrs)[6], size_t n)
{
    LOCK();
    s_mine_n = n > BEH_MINE_MAX ? BEH_MINE_MAX : n;
    memcpy(s_mine, addrs, s_mine_n * 6);
    UNLOCK();
}

bool behaviour_is_mine(const uint8_t addr[6])
{
    LOCK();
    bool m = mine_locked(addr);
    UNLOCK();
    return m;
}

void behaviour_init(void)
{
#ifndef BEHAVIOUR_HOST_TEST
    if (!s_lock)
        s_lock = xSemaphoreCreateMutex();
#endif
}
