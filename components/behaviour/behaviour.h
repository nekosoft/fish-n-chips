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
 *   DEAUTH     a flood of deauthentication / disassociation frames at one
 *              network, from promiscuous capture: BEH_DEAUTH_RATE frames a
 *              second of time actually spent on its channel, or a burst sent
 *              to everyone. A router kicking one client, or a phone roaming,
 *              sends one to three. Marked "probably forged" when the frames
 *              that claim to come from the access point are much louder or
 *              quieter than its own beacons.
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

/* Deauth flood (experimental: the setting is off by default). Rates are
 * frames a second of time the radio actually spent on the network's
 * channel. Set to "on", capture hears each channel for a few hundred ms a
 * scan sweep, so it looks back further; hopping (Radios on Wi-Fi only)
 * goes through the channels
 * faster and decides sooner. Starting guesses until they are tuned against
 * real captures. */
#define BEH_DEAUTH_RATE          10                 /* frames a second at one network -> flood */
#define BEH_DEAUTH_MIN_FRAMES    10                 /* ... and at least this many in the window */
#define BEH_DEAUTH_BCAST_MIN     8                  /* or this many sent to everyone: a broadcast burst */
#define BEH_DEAUTH_MIN_LISTEN_MS 150u               /* no rate from less listening than this */
#define BEH_DEAUTH_BUCKET_MS     2000u              /* frames and listening counted per 2 s */
#define BEH_DEAUTH_BUCKETS       16                 /* 32 s of history */
#define BEH_DEAUTH_WINDOW_MS     30000u             /* normal scanning: two or three sweeps */
#define BEH_DEAUTH_HOP_WINDOW_MS 8000u              /* hopping: two hop cycles or so */
#define BEH_DEAUTH_HOLD_MS       30000u             /* shown this long after the last time over the line */
#define BEH_DEAUTH_FORGED_DB     15                 /* deauths this far from the beacons' RSSI: forged */
#define BEH_DEAUTH_BEACON_MS     (2u * 60u * 1000u) /* a beacon RSSI this recent counts */
#define BEH_DEAUTH_MAX           6                  /* networks tracked at once */
#define BEH_DEAUTH_CLIENTS       4                  /* devices hit, kept per network */
#define BEH_DEAUTH_CHANNELS      13                 /* 2.4 GHz channels 1-13 */

/* The channel hopper (wifi_scan), between two IDF scans, with deauth
 * detection on and Radios on Wi-Fi only. With Bluetooth on there is no
 * hopper: capture listens on the time the IDF scan already has. Coexistence stays at the IDF default either way. */
#define BEH_DEAUTH_HOP_MS          6000u /* hopping between two IDF scans */
#define BEH_DEAUTH_HOP_DWELL_MS    200u  /* each channel */
#define BEH_DEAUTH_HOP_AP_DWELL_MS 600u  /* channels where the last scan heard access points */

#define BEH_MINE_MAX 32 /* ignored devices: BLE addresses or Wi-Fi BSSIDs */

typedef enum {
    BEH_ALERT_FOLLOWING = 0,
    BEH_ALERT_BLE_SPAM,
    BEH_ALERT_EVIL_TWIN,
    BEH_ALERT_DEAUTH,
} beh_alert_kind_t;

typedef struct {
    uint8_t addr[6]; /* MSB first */
    uint16_t frames;
} beh_client_t;

typedef struct {
    beh_alert_kind_t kind;
    /* FOLLOWING */
    sig_category_t cat;
    uint8_t addr[6];  /* NimBLE order (LSB first); DEAUTH: the BSSID, MSB first */
    int8_t rssi;      /* DEAUTH: of the deauth frames */
    uint16_t minutes; /* how long it has been with you */
    /* BLE_SPAM */
    uint16_t senders;
    /* EVIL_TWIN, DEAUTH */
    char ssid[33]; /* DEAUTH: "" until a beacon or a scan names the network */
    bool strong;   /* open + secured under one SSID (vs. vendor mismatch only) */
    /* DEAUTH */
    uint8_t channel;
    uint16_t rate;      /* frames a second, the peak of this flood; 0 = not measured */
    uint32_t frames;    /* deauth + disassoc frames heard at this network */
    uint32_t broadcast; /* ... of them sent to everyone */
    bool forged;        /* the access point's deauths are BEH_DEAUTH_FORGED_DB from its beacons */
    bool has_beacon;    /* beacon_rssi, security and pmf_required are known */
    int8_t ap_rssi;     /* deauths that claim to come from the access point (if any) */
    int8_t beacon_rssi;
    uint8_t security; /* wf_security_t of the network's beacons */
    bool pmf_required;
    uint8_t clients_n;
    beh_client_t clients[BEH_DEAUTH_CLIENTS]; /* the devices hit, most frames first */
} beh_alert_t;

typedef struct {
    const char *ssid;
    const uint8_t *bssid; /* 6 bytes, MSB first */
    bool open;            /* no encryption */
    int8_t rssi;
    uint8_t channel;
} beh_ap_t;

/* One captured deauthentication or disassociation frame. */
typedef struct {
    const uint8_t *addr1; /* receiver (all ff = everyone); MSB first */
    const uint8_t *addr2; /* sender */
    const uint8_t *addr3; /* BSSID */
    int8_t rssi;
    uint8_t channel;
} beh_deauth_t;

/* One captured beacon. */
typedef struct {
    const uint8_t *bssid; /* MSB first */
    const char *ssid;     /* "" if hidden */
    int8_t rssi;
    uint8_t channel;
    uint8_t security; /* wf_security_t */
    bool pmf_required;
} beh_beacon_t;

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

/* Promiscuous capture: the radio listened on `channel` for `ms`, every
 * deauth / disassoc frame, and every beacon. Beacons only count for
 * networks deauths have been heard at: they give the network name, its
 * security, and the RSSI the forged check compares against. */
void behaviour_wifi_listened(uint8_t channel, uint32_t ms, uint32_t now_ms);
void behaviour_wifi_deauth(const beh_deauth_t *f, uint32_t now_ms);
void behaviour_wifi_beacon(const beh_beacon_t *b, uint32_t now_ms);

/* The hopper is running: the shorter window (BEH_DEAUTH_HOP_WINDOW_MS). */
void behaviour_set_deauth_hopping(bool on);

/* Wi-Fi news from the last BEH_NEWS_HOLD_MS, newest first. */
size_t behaviour_wifi_news(beh_news_t *out, size_t max, uint32_t now_ms);

/* Current alerts, most serious first (following, spam, deauth, strong twin, weak twin). */
size_t behaviour_alerts(beh_alert_t *out, size_t max, uint32_t now_ms);

/* A radio was switched off: forget what it heard (Bluetooth: trackers
 * with you, popup spam; Wi-Fi: twins, news, the access points seen, deauth
 * floods), so
 * nothing it heard keeps alerting. */
void behaviour_forget_ble(void);
void behaviour_forget_wifi(void);

/* "Mine": replace the whole list (e.g. after loading from NVS). */
void behaviour_set_mine(const uint8_t (*addrs)[6], size_t n);
bool behaviour_is_mine(const uint8_t addr[6]);
