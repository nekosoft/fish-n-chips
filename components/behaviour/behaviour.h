#pragma once

/*
 * Behavioural detectors: things no single advert can tell you.
 *
 *   FOLLOWING  a tracker (sig_is_tracker) that has stayed with you for
 *              BEH_FOLLOW_MIN_MS, seen across the whole span and still near.
 *              Separated Apple / Google tags rotate their address only about
 *              daily, so the address is a usable identity. No GPS: a tag that
 *              is simply parked next to you while you sit still looks the same.
 *   BLE_SPAM   bursts of pairing-popup adverts (Apple proximity pair / nearby
 *              action, Samsung, Swift Pair, Fast Pair) from many new, close
 *              addresses at once: the Flipper-style "popup spam" attack.
 *              Earbuds in everyday use, far-off senders and addresses that
 *              have been around a while don't count, so a crowd is quiet.
 *   EVIL_TWIN  in one Wi-Fi scan, one SSID served both open and secured
 *              (strong), or from different vendors' hardware (weak).
 *
 * Wi-Fi news, information only (never an alert; the person judges):
 *   NEW_AP     an access point that turns up for a network name whose other
 *              access points have been around for BEH_AP_SETTLE_MS. Often a
 *              reboot or a hotspot; sometimes a twin switched on nearby.
 *   CLONE      one address heard on two channels, or both open and secured,
 *              in the same scan: a copied address.
 *
 * Devices the user ignores ("mine": their own tags, a neighbour's doorbell)
 * are never reported as following; the UI also keeps them out of ALERT.
 * Pure logic: callers pass the time, so it is host-testable. Thread-safe.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sigs.gen.h"

#define BEH_FOLLOW_MIN_MS      (20u * 60u * 1000u) /* with you this long -> following */
#define BEH_FOLLOW_BUCKET_MS   (5u * 60u * 1000u)  /* sightings counted per 5 min */
#define BEH_FOLLOW_MIN_BUCKETS 4                   /* ... in at least 4 of them */
#define BEH_FOLLOW_GAP_MS      (10u * 60u * 1000u) /* unseen this long -> it left, start over */
#define BEH_FOLLOW_NEAR_MS     (2u * 60u * 1000u)  /* must have been seen this recently */
#define BEH_FOLLOW_SLOTS       24

#define BEH_SPAM_WINDOW_MS   5000u
#define BEH_SPAM_MIN_SENDERS 6   /* addresses first heard (and counting) in the window */
#define BEH_SPAM_MIN_RSSI    -70 /* dBm; popups need the attacker close to work */
#define BEH_SPAM_HOLD_MS     15000u

#define BEH_TWIN_HOLD_MS 30000u
#define BEH_TWIN_MAX     4

#define BEH_AP_MAX       192                 /* access points remembered */
#define BEH_AP_SETTLE_MS (5u * 60u * 1000u)  /* a name's access points are "known" after this */
#define BEH_AP_FORGET_MS (30u * 60u * 1000u) /* unheard this long: forgotten */
#define BEH_NEWS_HOLD_MS (10u * 60u * 1000u) /* news shows this long */
#define BEH_NEWS_MAX     8

#define BEH_MINE_MAX 32 /* ignored devices: BLE addresses or Wi-Fi BSSIDs */

typedef enum {
    BEH_ALERT_FOLLOWING = 0,
    BEH_ALERT_BLE_SPAM,
    BEH_ALERT_EVIL_TWIN,
} beh_alert_kind_t;

typedef struct {
    beh_alert_kind_t kind;
    /* FOLLOWING */
    sig_category_t cat;
    uint8_t addr[6]; /* NimBLE order (LSB first) */
    int8_t rssi;
    uint16_t minutes; /* how long it has been with you */
    /* BLE_SPAM */
    uint16_t senders;
    /* EVIL_TWIN */
    char ssid[33];
    bool strong; /* open + secured under one SSID (vs. vendor mismatch only) */
} beh_alert_t;

typedef struct {
    const char *ssid;
    const uint8_t *bssid; /* 6 bytes, MSB first */
    bool open;            /* no encryption */
    int8_t rssi;
    uint8_t channel;
} beh_ap_t;

typedef enum { BEH_NEWS_NEW_AP = 0, BEH_NEWS_CLONE } beh_news_kind_t;

typedef struct {
    beh_news_kind_t kind;
    char ssid[33];
    uint8_t bssid[6]; /* MSB first */
    int8_t rssi;      /* when first heard */
    uint8_t channel;
    uint32_t at_ms;
} beh_news_t;

void behaviour_init(void);

/* Every advert from a device the classifier tagged `cat` (any category;
 * non-trackers are ignored). */
void behaviour_ble_seen(const uint8_t addr[6], sig_category_t cat, int8_t rssi, uint32_t now_ms);

/* Every advert, classified or not (popup-spam detection). Logs each popup
 * sender once, with whether it counts. */
void behaviour_ble_adv(const uint8_t addr[6], const uint8_t *ad, size_t len, int8_t rssi, uint32_t now_ms);

/* One completed Wi-Fi scan. */
void behaviour_wifi_scan(const beh_ap_t *aps, size_t n, uint32_t now_ms);

/* Wi-Fi news from the last BEH_NEWS_HOLD_MS, newest first. */
size_t behaviour_wifi_news(beh_news_t *out, size_t max, uint32_t now_ms);

/* Current alerts, most serious first (following, spam, strong twin, weak twin). */
size_t behaviour_alerts(beh_alert_t *out, size_t max, uint32_t now_ms);

/* A radio was switched off: forget what it heard (Bluetooth: trackers
 * with you, popup spam; Wi-Fi: twins, news, the access points seen), so
 * nothing it heard keeps alerting. */
void behaviour_forget_ble(void);
void behaviour_forget_wifi(void);

/* "Mine": replace the whole list (e.g. after loading from NVS). */
void behaviour_set_mine(const uint8_t (*addrs)[6], size_t n);
bool behaviour_is_mine(const uint8_t addr[6]);
