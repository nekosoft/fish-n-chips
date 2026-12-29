/* Host tests for components/behaviour (following / BLE spam / evil twin / Wi-Fi news / deauth).
 * Run: tests/host/run.sh. Time is simulated: every call takes now_ms. */
#include <stdio.h>
#include <string.h>

#include "behaviour.h"

static int s_fails, s_total;

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    s_fails += !ok;
    s_total++;
}

#define MIN(m) ((uint32_t)(m) * 60u * 1000u)
#define SEC(s) ((uint32_t)(s) * 1000u)

static size_t count(beh_alert_kind_t kind, uint32_t now, beh_alert_t *first)
{
    beh_alert_t a[16];
    size_t n = behaviour_alerts(a, 16, now), c = 0;
    for (size_t i = 0; i < n; i++)
        if (a[i].kind == kind) {
            if (!c && first)
                *first = a[i];
            c++;
        }
    return c;
}

static void addr_of(uint8_t out[6], int id)
{
    const uint8_t a[6] = {(uint8_t)id, 0x11, 0x22, 0x33, 0x44, 0xC5};
    memcpy(out, a, 6);
}

/* Each scenario uses its own address range and its own era of time. */
static void follow_scenarios(void)
{
    uint8_t tag[6];
    beh_alert_t a;

    /* A separated AirTag seen every 30 s. */
    addr_of(tag, 1);
    uint32_t t0 = MIN(1000);
    for (uint32_t t = 0; t <= MIN(19); t += SEC(30))
        behaviour_ble_seen(tag, SIG_CAT_AIRTAG, -60, t0 + t);
    check("follow: not yet at 19 min", count(BEH_ALERT_FOLLOWING, t0 + MIN(19), NULL) == 0);
    for (uint32_t t = MIN(19) + SEC(30); t <= MIN(21); t += SEC(30))
        behaviour_ble_seen(tag, SIG_CAT_AIRTAG, -60, t0 + t);
    check("follow: alert at 21 min", count(BEH_ALERT_FOLLOWING, t0 + MIN(21), &a) == 1);
    check("follow: reports category + minutes", a.cat == SIG_CAT_AIRTAG && a.minutes == 21);
    check("follow: clears once out of range 3 min", count(BEH_ALERT_FOLLOWING, t0 + MIN(24), NULL) == 0);

    /* Seen at the start and again 21 min later only: it left in between. */
    addr_of(tag, 2);
    t0 = MIN(2000);
    behaviour_ble_seen(tag, SIG_CAT_TILE, -70, t0);
    behaviour_ble_seen(tag, SIG_CAT_TILE, -70, t0 + MIN(21));
    check("follow: gap > 10 min restarts the clock", count(BEH_ALERT_FOLLOWING, t0 + MIN(21), NULL) == 0);

    /* Sparse: minutes 0-1, 11-12, 20-21 = buckets 0, 2, 4 only (gaps <= 10 min,
     * so no reset). */
    addr_of(tag, 3);
    t0 = MIN(3000);
    for (uint32_t m = 0; m <= 21; m += 1)
        if (m < 2 || (m >= 11 && m <= 12) || m >= 20)
            behaviour_ble_seen(tag, SIG_CAT_TILE, -70, t0 + MIN(m));
    check("follow: 3 of 5 buckets is not enough", count(BEH_ALERT_FOLLOWING, t0 + MIN(21), NULL) == 0);

    /* Marked mine. */
    addr_of(tag, 4);
    behaviour_set_mine((const uint8_t(*)[6])tag, 1);
    t0 = MIN(4000);
    for (uint32_t t = 0; t <= MIN(25); t += SEC(30))
        behaviour_ble_seen(tag, SIG_CAT_SMARTTAG_AWAY, -50, t0 + t);
    check("follow: 'mine' never alerts", count(BEH_ALERT_FOLLOWING, t0 + MIN(25), NULL) == 0);
    check("mine: lookup", behaviour_is_mine(tag));
    behaviour_set_mine(NULL, 0);
    check("follow: un-marking makes it visible", count(BEH_ALERT_FOLLOWING, t0 + MIN(25), NULL) == 1);

    /* Not a tracker (an iPhone near its owner): ignored. */
    addr_of(tag, 5);
    t0 = MIN(5000);
    for (uint32_t t = 0; t <= MIN(25); t += SEC(30))
        behaviour_ble_seen(tag, SIG_CAT_APPLE_FINDMY, -50, t0 + t);
    check("follow: non-tracker categories ignored", count(BEH_ALERT_FOLLOWING, t0 + MIN(25), NULL) == 0);

    /* 40 different trackers churn through the table, then one long follower. */
    t0 = MIN(6000);
    for (int i = 0; i < 40; i++) {
        addr_of(tag, 100 + i);
        behaviour_ble_seen(tag, SIG_CAT_TILE, -80, t0 + SEC(i));
    }
    addr_of(tag, 200);
    for (uint32_t t = SEC(60); t <= MIN(22); t += SEC(30))
        behaviour_ble_seen(tag, SIG_CAT_DULT, -65, t0 + t);
    check("follow: works after the table recycles",
          count(BEH_ALERT_FOLLOWING, t0 + MIN(22), &a) == 1 && a.cat == SIG_CAT_DULT);
}

/* `n` senders with fresh addresses (ids from `id`), one advert each, 100 ms apart. */
static void spam_burst(const uint8_t *ad, size_t len, int n, int id, int8_t rssi, uint32_t t)
{
    uint8_t mac[6];
    for (int i = 0; i < n; i++) {
        addr_of(mac, id + i);
        behaviour_ble_adv(mac, ad, len, rssi, t + (uint32_t)i * 100);
    }
}

static void spam_scenarios(void)
{
    static const uint8_t popup[] = {7, 0xFF, 0x4C, 0x00, 0x07, 0x19, 0x07, 0x02};  /* prefix 0x07: new device */
    static const uint8_t in_use[] = {7, 0xFF, 0x4C, 0x00, 0x07, 0x19, 0x01, 0x02}; /* prefix 0x01: paired */
    static const uint8_t plain[] = {5, 0xFF, 0x4C, 0x00, 0x10, 0x05};
    static const uint8_t swift[] = {6, 0xFF, 0x06, 0x00, 0x03, 0x00, 0x80};
    static const uint8_t fp_pairing[] = {6, 0x16, 0x2C, 0xFE, 0x12, 0x34, 0x56};              /* model ID only */
    static const uint8_t fp_everyday[] = {8, 0x16, 0x2C, 0xFE, 0x00, 0x20, 0xAA, 0xBB, 0xCC}; /* account filter */
    uint8_t mac[6];
    beh_alert_t a;
    uint32_t t0 = MIN(10000);

    addr_of(mac, 1);
    for (int i = 0; i < 20; i++)
        behaviour_ble_adv(mac, popup, sizeof popup, -50, t0 + (uint32_t)i * 100);
    check("spam: one chatty AirPods case is not spam", count(BEH_ALERT_BLE_SPAM, t0 + SEC(2), NULL) == 0);

    spam_burst(popup, sizeof popup, BEH_SPAM_MIN_SENDERS - 2, 10, -50, t0 + SEC(3));
    check("spam: one short of the threshold is quiet", count(BEH_ALERT_BLE_SPAM, t0 + SEC(4), NULL) == 0);
    spam_burst(popup, sizeof popup, 1, 30, -50, t0 + SEC(4));
    check("spam: reaching the threshold in 5 s trips it",
          count(BEH_ALERT_BLE_SPAM, t0 + SEC(5), &a) == 1 && a.senders == BEH_SPAM_MIN_SENDERS);

    t0 = MIN(11000);
    spam_burst(popup, sizeof popup, 3, 40, -50, t0);
    check("spam: clears after the hold time", count(BEH_ALERT_BLE_SPAM, t0 + SEC(1), NULL) == 0);

    spam_burst(plain, sizeof plain, 12, 50, -50, t0 + SEC(10));
    check("spam: non-popup adverts don't count", count(BEH_ALERT_BLE_SPAM, t0 + SEC(12), NULL) == 0);

    spam_burst(swift, sizeof swift, 8, 70, -50, t0 + SEC(20));
    check("spam: Swift Pair flood", count(BEH_ALERT_BLE_SPAM, t0 + SEC(21), &a) == 1 && a.senders == 8);

    /* A conference hall: lots of earbuds, none of it an attack. */
    t0 = MIN(12000);
    spam_burst(in_use, sizeof in_use, 30, 100, -50, t0);
    check("spam: a crowd's paired AirPods don't count", count(BEH_ALERT_BLE_SPAM, t0 + SEC(3), NULL) == 0);
    spam_burst(fp_everyday, sizeof fp_everyday, 30, 140, -50, t0 + SEC(30));
    check("spam: Fast Pair outside pairing mode doesn't count", count(BEH_ALERT_BLE_SPAM, t0 + SEC(33), NULL) == 0);
    spam_burst(popup, sizeof popup, 30, 180, BEH_SPAM_MIN_RSSI - 15, t0 + SEC(60));
    check("spam: far-off popup senders don't count", count(BEH_ALERT_BLE_SPAM, t0 + SEC(63), NULL) == 0);

    /* Ten genuine pairing-mode senders that have been around for a minute:
     * still sending, but not new, so not a burst. */
    t0 = MIN(13000);
    for (int i = 0; i < 10; i++) {
        addr_of(mac, 220 + i);
        behaviour_ble_adv(mac, popup, sizeof popup, -50, t0 + (uint32_t)i * SEC(6));
    }
    for (uint32_t t = SEC(60); t <= SEC(65); t += SEC(1))
        for (int i = 0; i < 10; i++) {
            addr_of(mac, 220 + i);
            behaviour_ble_adv(mac, popup, sizeof popup, -50, t0 + t);
        }
    check("spam: senders that stay around are not a burst", count(BEH_ALERT_BLE_SPAM, t0 + SEC(65), NULL) == 0);

    t0 = MIN(14000);
    spam_burst(fp_pairing, sizeof fp_pairing, 10, 240, -50, t0);
    check("spam: Fast Pair pairing-mode flood", count(BEH_ALERT_BLE_SPAM, t0 + SEC(1), &a) == 1 && a.senders == 10);
}

static void twin_scenarios(void)
{
    beh_alert_t a;
    uint32_t t0 = MIN(20000);
    const uint8_t v1a[6] = {0x00, 0x11, 0x22, 1, 1, 1}, v1b[6] = {0x00, 0x11, 0x22, 2, 2, 2};
    const uint8_t v2[6] = {0x3C, 0x71, 0xBF, 3, 3, 3};
    const uint8_t la1[6] = {0x02, 0x11, 0x22, 4, 4, 4}, la2[6] = {0x06, 0x11, 0x22, 5, 5, 5};

    beh_ap_t mesh[] = {
        {"Home", v1a, false, 0, 0}, {"Home", v1b, false, 0, 0}, {"Home", la1, false, 0, 0}, {"Guest", la2, true, 0, 0}};
    behaviour_wifi_scan(mesh, 4, t0);
    check("twin: same-vendor mesh + LA guest SSID is fine", count(BEH_ALERT_EVIL_TWIN, t0, NULL) == 0);

    beh_ap_t open_twin[] = {{"Cafe", v1a, false, 0, 0}, {"Cafe", la1, true, 0, 0}, {"Other", v2, false, 0, 0}};
    behaviour_wifi_scan(open_twin, 3, t0 + SEC(5));
    check("twin: open + secured under one SSID (strong)",
          count(BEH_ALERT_EVIL_TWIN, t0 + SEC(5), &a) == 1 && a.strong && strcmp(a.ssid, "Cafe") == 0);

    beh_ap_t vendor_twin[] = {{"Office", v1a, false, 0, 0}, {"Office", v2, false, 0, 0}};
    behaviour_wifi_scan(vendor_twin, 2, t0 + SEC(10));
    check("twin: two vendors, both secured (weak)", count(BEH_ALERT_EVIL_TWIN, t0 + SEC(10), &a) == 1 && !a.strong);
    check("twin: expires after 30 s without a rescan", count(BEH_ALERT_EVIL_TWIN, t0 + SEC(45), NULL) == 0);

    beh_ap_t hidden[] = {{"", v1a, true, 0, 0}, {"", v2, false, 0, 0}};
    behaviour_wifi_scan(hidden, 2, t0 + SEC(50));
    check("twin: hidden SSIDs ignored", count(BEH_ALERT_EVIL_TWIN, t0 + SEC(50), NULL) == 0);
}

static size_t news(beh_news_kind_t kind, uint32_t now, beh_news_t *first)
{
    beh_news_t nw[BEH_NEWS_MAX];
    size_t n = behaviour_wifi_news(nw, BEH_NEWS_MAX, now), c = 0;
    for (size_t i = 0; i < n; i++)
        if (nw[i].kind == kind) {
            if (!c && first)
                *first = nw[i];
            c++;
        }
    return c;
}

static void news_scenarios(void)
{
    beh_news_t nw;
    uint32_t t0 = MIN(30000);
    const uint8_t a[6] = {0x00, 0x11, 0x22, 7, 0, 1}, b[6] = {0x00, 0x11, 0x22, 7, 0, 2};
    const uint8_t c[6] = {0x00, 0x11, 0x22, 7, 0, 3}, d[6] = {0x3C, 0x71, 0xBF, 7, 0, 4};
    beh_ap_t venue[] = {{"Venue", a, false, -60, 1}, {"Venue", b, false, -70, 6}};
    for (uint32_t t = 0; t <= MIN(6); t += SEC(4))
        behaviour_wifi_scan(venue, 2, t0 + t);
    check("news: nothing while the same access points stay", news(BEH_NEWS_NEW_AP, t0 + MIN(6), NULL) == 0);

    beh_ap_t plus[] = {{"Venue", a, false, -60, 1}, {"Venue", b, false, -70, 6}, {"Venue", d, false, -42, 11}};
    behaviour_wifi_scan(plus, 3, t0 + MIN(6) + SEC(4));
    check("news: a new access point for a settled name", news(BEH_NEWS_NEW_AP, t0 + MIN(7), &nw) == 1 &&
                                                             memcmp(nw.bssid, d, 6) == 0 && nw.rssi == -42 &&
                                                             strcmp(nw.ssid, "Venue") == 0);
    behaviour_wifi_scan(plus, 3, t0 + MIN(7));
    check("news: reported once", news(BEH_NEWS_NEW_AP, t0 + MIN(7), NULL) == 1);
    check("news: gone after the hold time",
          news(BEH_NEWS_NEW_AP, t0 + MIN(6) + SEC(4) + BEH_NEWS_HOLD_MS + 1, NULL) == 0);

    /* Just arrived: everything is new, nothing is settled yet. */
    t0 = MIN(40000);
    beh_ap_t cafe[] = {{"Cafe", a, false, -60, 1}};
    behaviour_wifi_scan(cafe, 1, t0);
    beh_ap_t cafe2[] = {{"Cafe", a, false, -60, 1}, {"Cafe", c, false, -50, 6}};
    behaviour_wifi_scan(cafe2, 2, t0 + MIN(1));
    check("news: nothing before a name has settled", news(BEH_NEWS_NEW_AP, t0 + MIN(1), NULL) == 0);
    beh_ap_t other[] = {{"Cafe", a, false, -60, 1}, {"Cafe", c, false, -50, 6}, {"Elsewhere", d, false, -40, 6}};
    behaviour_wifi_scan(other, 3, t0 + MIN(7));
    check("news: a brand-new name is not news", news(BEH_NEWS_NEW_AP, t0 + MIN(7), NULL) == 0);

    t0 = MIN(50000);
    beh_ap_t clone[] = {{"Bank", a, false, -55, 1}, {"Bank", a, false, -48, 11}};
    behaviour_wifi_scan(clone, 2, t0);
    check("news: one address on two channels is a clone",
          news(BEH_NEWS_CLONE, t0, &nw) == 1 && memcmp(nw.bssid, a, 6) == 0);
    beh_ap_t clone2[] = {{"Bank2", b, false, -55, 6}, {"Bank2", b, true, -48, 6}};
    behaviour_wifi_scan(clone2, 2, t0 + SEC(4));
    check("news: one address open and secured is a clone", news(BEH_NEWS_CLONE, t0 + SEC(4), NULL) == 2);
}

/* A radio switched off: what it heard stops alerting at once. */
static void forget_scenarios(void)
{
    uint8_t tag[6];
    addr_of(tag, 90);
    uint32_t t0 = MIN(55000);
    for (uint32_t t = 0; t <= MIN(21); t += SEC(30))
        behaviour_ble_seen(tag, SIG_CAT_AIRTAG, -60, t0 + t);
    check("forget: following before Bluetooth goes off", count(BEH_ALERT_FOLLOWING, t0 + MIN(21), NULL) == 1);
    behaviour_forget_ble();
    check("forget: no following once Bluetooth is off", count(BEH_ALERT_FOLLOWING, t0 + MIN(21), NULL) == 0);

    const uint8_t v1[6] = {0x3C, 0x71, 0xBF, 8, 0, 1}, la[6] = {0x02, 0x11, 0x22, 8, 0, 2};
    beh_ap_t twin[] = {{"Lobby", v1, false, -60, 1}, {"Lobby", la, true, -60, 6}};
    behaviour_wifi_scan(twin, 2, t0 + MIN(22));
    check("forget: twin before Wi-Fi goes off", count(BEH_ALERT_EVIL_TWIN, t0 + MIN(22), NULL) == 1);
    behaviour_forget_wifi();
    check("forget: no twin once Wi-Fi is off", count(BEH_ALERT_EVIL_TWIN, t0 + MIN(22), NULL) == 0);
}

static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

/* `n` deauths `ms_apart`, from `from` to `to`, at network `bssid`. */
static void deauths(const uint8_t *bssid, const uint8_t *from, const uint8_t *to, int n, uint32_t ms_apart, int8_t rssi,
                    uint8_t channel, uint32_t t)
{
    for (int i = 0; i < n; i++) {
        beh_deauth_t f = {.addr1 = to, .addr2 = from, .addr3 = bssid, .rssi = rssi, .channel = channel};
        behaviour_wifi_deauth(&f, t + (uint32_t)i * ms_apart);
    }
}

static void beacon(const uint8_t *bssid, const char *ssid, int8_t rssi, uint8_t channel, uint32_t t)
{
    beh_beacon_t b = {.bssid = bssid, .ssid = ssid, .rssi = rssi, .channel = channel, .security = 3};
    behaviour_wifi_beacon(&b, t);
}

static void deauth_scenarios(void)
{
    beh_alert_t a;
    const uint8_t ap[6] = {0x3C, 0x71, 0xBF, 9, 0, 1}, ap2[6] = {0x3C, 0x71, 0xBF, 9, 0, 2};
    const uint8_t phone[6] = {0xA4, 0x83, 0xE7, 9, 1, 1}, laptop[6] = {0x8C, 0x85, 0x90, 9, 1, 2};

    /* Normal scanning: one 360 ms stop on channel 6 during a sweep, an
     * aireplay-style flood at the phone (both directions), then the scan
     * credits the channel's share of the sweep. */
    uint32_t t0 = MIN(60000);
    deauths(ap, ap, phone, 30, 10, -50, 6, t0);
    deauths(ap, phone, ap, 10, 10, -50, 6, t0 + 300);
    behaviour_wifi_listened(6, 770, t0 + SEC(9));
    check("deauth: a flood alerts", count(BEH_ALERT_DEAUTH, t0 + SEC(9), &a) == 1);
    check("deauth: reports network, channel, rate and frames",
          memcmp(a.addr, ap, 6) == 0 && a.channel == 6 && a.rate >= 50 && a.frames == 40 && a.broadcast == 0);
    check("deauth: the phone is the device hit",
          a.clients_n == 1 && memcmp(a.clients[0].addr, phone, 6) == 0 && a.clients[0].frames == 40);
    check("deauth: equal signal is not forged", !a.forged);
    check("deauth: still showing during the hold", count(BEH_ALERT_DEAUTH, t0 + SEC(30), NULL) == 1);
    check("deauth: clears after the hold", count(BEH_ALERT_DEAUTH, t0 + SEC(9) + BEH_DEAUTH_HOLD_MS + 1, NULL) == 0);

    /* A router kicking one client: a deauth and two retries. */
    t0 = MIN(61000);
    deauths(ap, ap, phone, 3, 5, -50, 6, t0);
    behaviour_wifi_listened(6, 360, t0 + 300);
    check("deauth: a router kicking one client doesn't", count(BEH_ALERT_DEAUTH, t0 + 300, NULL) == 0);

    /* Roaming: six devices each leave one access point within 10 s. */
    t0 = MIN(62000);
    const uint8_t *who[] = {phone, laptop, phone, laptop, phone, laptop};
    for (int i = 0; i < 6; i++) {
        uint8_t dev[6];
        memcpy(dev, who[i], 6);
        dev[5] = (uint8_t)(0x40 + i);
        deauths(ap2, dev, ap2, 1, 0, -60, 11, t0 + SEC(i * 2));
        behaviour_wifi_listened(11, 360, t0 + SEC(i * 2) + 100);
    }
    check("deauth: roaming doesn't", count(BEH_ALERT_DEAUTH, t0 + SEC(11), NULL) == 0);

    /* The same dozen frames, but over 10 s of hopper listening: about
     * one a second, normal traffic. */
    behaviour_set_deauth_hopping(true);
    t0 = MIN(63000);
    for (int i = 0; i < 6; i++) {
        behaviour_wifi_listened(1, 1000, t0 + SEC(i));
        deauths(ap2, ap2, laptop, 2, 100, -60, 1, t0 + SEC(i));
    }
    check("deauth: a slow trickle over long listening doesn't", count(BEH_ALERT_DEAUTH, t0 + SEC(6), NULL) == 0);
    /* ... and a real flood while hopping: 200 ms stop, 20 frames. */
    t0 = MIN(64000);
    behaviour_wifi_listened(1, 200, t0);
    deauths(ap2, ap2, laptop, 20, 10, -60, 1, t0);
    check("deauth: the hopper catches a flood in one stop", count(BEH_ALERT_DEAUTH, t0 + 300, NULL) == 1);
    behaviour_set_deauth_hopping(false);

    /* A broadcast burst, before the scan has said how long it listened. */
    t0 = MIN(65000);
    deauths(ap, ap, BCAST, BEH_DEAUTH_BCAST_MIN, 5, -55, 6, t0);
    check("deauth: a broadcast burst alerts", count(BEH_ALERT_DEAUTH, t0 + SEC(1), &a) == 1);
    check("deauth: ... marked broadcast, no devices",
          a.broadcast == BEH_DEAUTH_BCAST_MIN && a.clients_n == 0 && a.rate == 0);
    t0 = MIN(66000);
    deauths(ap, ap, BCAST, 2, 5, -55, 6, t0);
    check("deauth: an access point's goodbye to everyone doesn't", count(BEH_ALERT_DEAUTH, t0 + SEC(1), NULL) == 0);

    /* Forged: the access point's beacons arrive at -72 dBm, its "deauths" at
     * -40. The network name comes from the beacons. */
    t0 = MIN(67000);
    deauths(ap, ap, phone, 1, 0, -40, 6, t0);
    beacon(ap, "office-wifi", -72, 6, t0 + 50);
    beacon(ap, "office-wifi", -72, 6, t0 + 150);
    deauths(ap, ap, phone, 25, 10, -40, 6, t0 + 200);
    deauths(ap, ap, laptop, 15, 10, -41, 6, t0 + 500);
    behaviour_wifi_listened(6, 770, t0 + SEC(9));
    check("deauth: forged flood alerts", count(BEH_ALERT_DEAUTH, t0 + SEC(9), &a) == 1);
    check("deauth: ... marked probably forged", a.forged && a.has_beacon && a.beacon_rssi == -72 && a.ap_rssi == -41);
    check("deauth: ... named from its beacons", strcmp(a.ssid, "office-wifi") == 0 && a.security == 3);
    check("deauth: ... devices hit, most first", a.clients_n == 2 && memcmp(a.clients[0].addr, phone, 6) == 0 &&
                                                     a.clients[0].frames == 26 && a.clients[1].frames == 15);

    /* Named from a scan when no beacon came through capture. */
    t0 = MIN(68000);
    const uint8_t ap3[6] = {0x3C, 0x71, 0xBF, 9, 0, 3};
    beh_ap_t scan[] = {{"Bistro", ap3, false, -60, 11}};
    behaviour_wifi_scan(scan, 1, t0);
    deauths(ap3, ap3, phone, 20, 10, -60, 11, t0 + 100);
    behaviour_wifi_listened(11, 500, t0 + SEC(1));
    check("deauth: named from the scan",
          count(BEH_ALERT_DEAUTH, t0 + SEC(1), &a) == 1 && strcmp(a.ssid, "Bistro") == 0 && !a.has_beacon && !a.forged);
    behaviour_forget_wifi();
    check("deauth: gone once Wi-Fi is off", count(BEH_ALERT_DEAUTH, t0 + SEC(1), NULL) == 0);
}

int main(void)
{
    behaviour_init();
    follow_scenarios();
    spam_scenarios();
    twin_scenarios();
    news_scenarios();
    forget_scenarios();
    deauth_scenarios();
    printf("\n%d/%d passed\n", s_total - s_fails, s_total);
    return s_fails != 0;
}
