/* Host tests for the 802.11 management-frame parser. Frames are built here
 * byte by byte from the published layout (IEEE 802.11-2020 section 9), so
 * the test does not share code with the parser. */
#include <stdio.h>
#include <string.h>

#include "wifi_frames.h"

static int s_run, s_fail;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        s_run++;                                                                                                       \
        if (!(cond)) {                                                                                                 \
            s_fail++;                                                                                                  \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                                                     \
        }                                                                                                              \
    } while (0)

static const uint8_t AP[6] = {0x3C, 0x71, 0xBF, 0x01, 0x02, 0x03};
static const uint8_t PHONE[6] = {0xA4, 0x83, 0xE7, 0x10, 0x20, 0x30};
static const uint8_t ALL[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

/* Management header: frame control, duration, addr1-3, sequence control. */
static size_t mgmt_header(uint8_t *f, int subtype, const uint8_t *a1, const uint8_t *a2, const uint8_t *a3)
{
    f[0] = (uint8_t)(subtype << 4); /* type 0 (management), version 0 */
    f[1] = 0x00;                    /* flags */
    f[2] = 0x3A;                    /* duration */
    f[3] = 0x01;
    memcpy(&f[4], a1, 6);
    memcpy(&f[10], a2, 6);
    memcpy(&f[16], a3, 6);
    f[22] = 0x10; /* sequence 1, fragment 0 */
    f[23] = 0x00;
    return 24;
}

/* Beacon fixed fields: timestamp, interval 100 TU, capability. */
static size_t beacon_fixed(uint8_t *f, size_t i, int privacy)
{
    memset(&f[i], 0, 8);
    f[i + 8] = 0x64;
    f[i + 9] = 0x00;
    f[i + 10] = (uint8_t)(0x01 | (privacy ? 0x10 : 0)); /* ESS, privacy */
    f[i + 11] = 0x04;                                   /* short slot time */
    return i + 12;
}

static size_t ie(uint8_t *f, size_t i, uint8_t id, const void *body, uint8_t n)
{
    f[i] = id;
    f[i + 1] = n;
    memcpy(&f[i + 2], body, n);
    return i + 2 + n;
}

/* RSN element body: version 1, group CCMP, pairwise CCMP, the AKMs given,
 * then capabilities. */
static uint8_t rsn_body(uint8_t *b, const uint8_t *akms, int n_akm, uint16_t cap)
{
    uint8_t i = 0;
    b[i++] = 0x01;
    b[i++] = 0x00;
    const uint8_t ccmp[4] = {0x00, 0x0F, 0xAC, 0x04};
    memcpy(&b[i], ccmp, 4);
    i += 4;
    b[i++] = 0x01;
    b[i++] = 0x00;
    memcpy(&b[i], ccmp, 4);
    i += 4;
    b[i++] = (uint8_t)n_akm;
    b[i++] = 0x00;
    for (int k = 0; k < n_akm; k++) {
        b[i++] = 0x00;
        b[i++] = 0x0F;
        b[i++] = 0xAC;
        b[i++] = akms[k];
    }
    b[i++] = (uint8_t)cap;
    b[i++] = (uint8_t)(cap >> 8);
    return i;
}

static void test_deauth(void)
{
    uint8_t f[64];
    wf_header_t h;

    /* AP kicks a phone: reason 7 (class 3 frame from a non-associated station). */
    size_t n = mgmt_header(f, WF_SUBTYPE_DEAUTH, PHONE, AP, AP);
    f[n++] = 0x07;
    f[n++] = 0x00;
    CHECK(wf_parse_header(f, n, &h));
    CHECK(h.type == WF_TYPE_MGMT && h.subtype == WF_SUBTYPE_DEAUTH);
    CHECK(memcmp(h.addr1, PHONE, 6) == 0 && memcmp(h.addr2, AP, 6) == 0 && memcmp(h.addr3, AP, 6) == 0);
    CHECK(h.reason == 7 && !h.protected_frame);
    CHECK(!wf_is_broadcast(h.addr1));

    /* To everyone, disassociation, reason 3 (station leaving). */
    n = mgmt_header(f, WF_SUBTYPE_DISASSOC, ALL, AP, AP);
    f[n++] = 0x03;
    f[n++] = 0x00;
    CHECK(wf_parse_header(f, n, &h));
    CHECK(h.subtype == WF_SUBTYPE_DISASSOC && h.reason == 3 && wf_is_broadcast(h.addr1));

    /* Reason codes are little-endian. */
    n = mgmt_header(f, WF_SUBTYPE_DEAUTH, PHONE, AP, AP);
    f[n++] = 0x22;
    f[n++] = 0x01;
    CHECK(wf_parse_header(f, n, &h) && h.reason == 0x0122);

    /* A protected deauth (PMF): the body is encrypted, so no reason. */
    n = mgmt_header(f, WF_SUBTYPE_DEAUTH, PHONE, AP, AP);
    f[1] = 0x40;
    f[n++] = 0x07;
    f[n++] = 0x00;
    CHECK(wf_parse_header(f, n, &h) && h.protected_frame && h.reason == 0);

    /* Header only, no reason code. */
    n = mgmt_header(f, WF_SUBTYPE_DEAUTH, PHONE, AP, AP);
    CHECK(wf_parse_header(f, n, &h) && h.reason == 0);

    /* Too short for the addresses. */
    CHECK(!wf_parse_header(f, 23, &h));
    CHECK(!wf_parse_header(f, 0, &h));

    /* A data frame (type 2): parsed, not mistaken for a deauth. */
    n = mgmt_header(f, 0, PHONE, AP, AP);
    f[0] = 0x08; /* type 2, subtype 0 */
    f[n++] = 0x07;
    f[n++] = 0x00;
    CHECK(wf_parse_header(f, n, &h) && h.type == WF_TYPE_DATA && h.reason == 0);
}

static void test_beacon(void)
{
    uint8_t f[256], body[64] = {0};
    wf_beacon_t b;
    wf_header_t h;

    /* Open cafe network. */
    size_t n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 0);
    n = ie(f, n, 0, "CafeFree", 8);
    const uint8_t rates[] = {0x82, 0x84, 0x8B, 0x96};
    n = ie(f, n, 1, rates, sizeof(rates));
    CHECK(wf_parse_header(f, n, &h) && h.subtype == WF_SUBTYPE_BEACON && memcmp(h.addr3, AP, 6) == 0);
    CHECK(wf_parse_beacon(f, n, &b));
    CHECK(strcmp(b.ssid, "CafeFree") == 0 && !b.hidden);
    CHECK(b.security == WF_SEC_OPEN && !b.pmf_capable && !b.pmf_required);

    /* WPA2-PSK, PMF off. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    n = ie(f, n, 0, "office-wifi", 11);
    const uint8_t psk[] = {2};
    n = ie(f, n, 48, body, rsn_body(body, psk, 1, 0x000C));
    CHECK(wf_parse_beacon(f, n, &b) && strcmp(b.ssid, "office-wifi") == 0);
    CHECK(b.security == WF_SEC_WPA2 && !b.pmf_capable && !b.pmf_required);

    /* WPA2/WPA3 transition: PSK + SAE, PMF capable. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    n = ie(f, n, 0, "home", 4);
    const uint8_t mixed[] = {2, 8};
    n = ie(f, n, 48, body, rsn_body(body, mixed, 2, 0x0080));
    CHECK(wf_parse_beacon(f, n, &b) && b.security == WF_SEC_WPA2_WPA3 && b.pmf_capable && !b.pmf_required);

    /* WPA3 only: SAE, PMF required. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    n = ie(f, n, 0, "home6", 5);
    const uint8_t sae[] = {8};
    n = ie(f, n, 48, body, rsn_body(body, sae, 1, 0x00C0));
    CHECK(wf_parse_beacon(f, n, &b) && b.security == WF_SEC_WPA3 && b.pmf_capable && b.pmf_required);

    /* Enterprise: 802.1X. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    n = ie(f, n, 0, "eduroam", 7);
    const uint8_t dot1x[] = {1};
    n = ie(f, n, 48, body, rsn_body(body, dot1x, 1, 0));
    CHECK(wf_parse_beacon(f, n, &b) && b.security == WF_SEC_ENTERPRISE);

    /* Old WPA: the Microsoft vendor element, no RSN. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    n = ie(f, n, 0, "oldrouter", 9);
    const uint8_t wpa[] = {0x00, 0x50, 0xF2, 0x01, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02};
    n = ie(f, n, 221, wpa, sizeof(wpa));
    CHECK(wf_parse_beacon(f, n, &b) && b.security == WF_SEC_WPA);

    /* Another vendor element (WMM, type 2) is not WPA: privacy bit only = WEP. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    n = ie(f, n, 0, "wep", 3);
    const uint8_t wmm[] = {0x00, 0x50, 0xF2, 0x02, 0x01, 0x01};
    n = ie(f, n, 221, wmm, sizeof(wmm));
    CHECK(wf_parse_beacon(f, n, &b) && b.security == WF_SEC_WEP);

    /* Hidden: empty name, and a name of zeros. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    n = ie(f, n, 0, "", 0);
    CHECK(wf_parse_beacon(f, n, &b) && b.hidden && b.ssid[0] == 0);
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    const uint8_t zeros[6] = {0};
    n = ie(f, n, 0, zeros, 6);
    CHECK(wf_parse_beacon(f, n, &b) && b.hidden && b.ssid[0] == 0);

    /* A 32-byte name fits exactly. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 0);
    n = ie(f, n, 0, "abcdefghijklmnopqrstuvwxyz012345", 32);
    CHECK(wf_parse_beacon(f, n, &b) && strlen(b.ssid) == 32);

    /* Truncated element list: the name before it survives, the cut RSN is ignored. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    n = ie(f, n, 0, "cut", 3);
    size_t full = ie(f, n, 48, body, rsn_body(body, sae, 1, 0x00C0));
    CHECK(wf_parse_beacon(f, full - 5, &b) && strcmp(b.ssid, "cut") == 0 && b.security == WF_SEC_WEP);

    /* An RSN element that stops after the group cipher. */
    n = mgmt_header(f, WF_SUBTYPE_BEACON, ALL, AP, AP);
    n = beacon_fixed(f, n, 1);
    n = ie(f, n, 48, body, 6);
    CHECK(wf_parse_beacon(f, n, &b) && b.security == WF_SEC_WPA2 && b.hidden);

    /* Too short for the fixed fields. */
    CHECK(!wf_parse_beacon(f, 24 + 11, &b));
}

static void test_names(void)
{
    CHECK(strcmp(wf_security_name(WF_SEC_OPEN), "open") == 0);
    CHECK(strcmp(wf_security_name(WF_SEC_WPA3), "WPA3") == 0);
    CHECK(strcmp(wf_security_name(200), "?") == 0);
}

int main(void)
{
    test_deauth();
    test_beacon();
    test_names();
    printf("%d checks, %d failed\n", s_run, s_fail);
    return s_fail != 0;
}
