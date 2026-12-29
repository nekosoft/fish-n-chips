#include "wifi_frames.h"

#include <string.h>

/* Beacon body: timestamp (8), interval (2), capability (2), then elements. */
#define BEACON_FIXED_LEN 12
#define CAP_PRIVACY      0x0010

#define IE_SSID   0
#define IE_RSN    48
#define IE_VENDOR 221

/* AKM suite types under 00-0F-AC (IEEE 802.11 table 9-151). */
#define AKM_PSK        2
#define AKM_FT_PSK     4
#define AKM_PSK_SHA256 6
#define AKM_SAE        8
#define AKM_FT_SAE     9
#define AKM_SAE_EXT    24

#define RSN_CAP_MFPR 0x0040
#define RSN_CAP_MFPC 0x0080

static const uint8_t OUI_IEEE[3] = {0x00, 0x0F, 0xAC};
static const uint8_t OUI_MS_WPA[4] = {0x00, 0x50, 0xF2, 0x01}; /* Microsoft OUI, type 1: WPA */

static uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

bool wf_parse_header(const uint8_t *frame, size_t len, wf_header_t *out)
{
    memset(out, 0, sizeof(*out));
    if (len < WF_HEADER_LEN)
        return false;
    out->type = (frame[0] >> 2) & 0x3;
    out->subtype = (frame[0] >> 4) & 0xF;
    out->protected_frame = frame[1] & 0x40;
    memcpy(out->addr1, &frame[4], 6);
    memcpy(out->addr2, &frame[10], 6);
    memcpy(out->addr3, &frame[16], 6);
    if (out->type == WF_TYPE_MGMT && (out->subtype == WF_SUBTYPE_DEAUTH || out->subtype == WF_SUBTYPE_DISASSOC) &&
        len >= WF_HEADER_LEN + 2 && !out->protected_frame)
        out->reason = rd_u16(&frame[WF_HEADER_LEN]);
    return true;
}

/* What an RSN element says: which AKMs, and the PMF bits. */
static void parse_rsn(const uint8_t *p, size_t n, wf_beacon_t *out)
{
    bool psk = false, sae = false, other = false;
    size_t i = 2 + 4; /* version, group cipher */
    if (n < i + 2) {
        out->security = WF_SEC_WPA2; /* no suite lists: call it WPA2 */
        return;
    }
    i += 2 + 4u * rd_u16(&p[i]); /* pairwise ciphers */
    if (n < i + 2) {
        out->security = WF_SEC_WPA2;
        return;
    }
    uint16_t akms = rd_u16(&p[i]);
    i += 2;
    for (uint16_t k = 0; k < akms && i + 4 <= n; k++, i += 4) {
        if (memcmp(&p[i], OUI_IEEE, 3) != 0) {
            other = true;
            continue;
        }
        switch (p[i + 3]) {
        case AKM_PSK:
        case AKM_FT_PSK:
        case AKM_PSK_SHA256:
            psk = true;
            break;
        case AKM_SAE:
        case AKM_FT_SAE:
        case AKM_SAE_EXT:
            sae = true;
            break;
        default: /* 802.1X and the rest */
            other = true;
            break;
        }
    }
    if (i + 2 <= n) {
        uint16_t cap = rd_u16(&p[i]);
        out->pmf_capable = cap & RSN_CAP_MFPC;
        out->pmf_required = cap & RSN_CAP_MFPR;
    }
    out->security = other ? WF_SEC_ENTERPRISE : sae ? (psk ? WF_SEC_WPA2_WPA3 : WF_SEC_WPA3) : WF_SEC_WPA2;
}

bool wf_parse_beacon(const uint8_t *frame, size_t len, wf_beacon_t *out)
{
    memset(out, 0, sizeof(*out));
    if (len < WF_HEADER_LEN + BEACON_FIXED_LEN)
        return false;
    uint16_t cap = rd_u16(&frame[WF_HEADER_LEN + 10]);
    bool rsn = false, wpa = false, have_ssid = false;
    size_t i = WF_HEADER_LEN + BEACON_FIXED_LEN;
    while (i + 2 <= len) {
        uint8_t id = frame[i], n = frame[i + 1];
        const uint8_t *p = &frame[i + 2];
        if (i + 2 + n > len)
            break; /* truncated */
        if (id == IE_SSID && !have_ssid) {
            have_ssid = true;
            size_t k = n < WF_SSID_LEN - 1 ? n : WF_SSID_LEN - 1;
            memcpy(out->ssid, p, k);
            out->ssid[k] = 0;
        } else if (id == IE_RSN && !rsn) {
            rsn = true;
            parse_rsn(p, n, out);
        } else if (id == IE_VENDOR && n >= 4 && memcmp(p, OUI_MS_WPA, 4) == 0) {
            wpa = true;
        }
        i += 2 + n;
    }
    /* Hidden networks send an empty name, or the right length of zeros. */
    out->hidden = out->ssid[0] == 0;
    if (!rsn)
        out->security = wpa ? WF_SEC_WPA : (cap & CAP_PRIVACY) ? WF_SEC_WEP : WF_SEC_OPEN;
    return true;
}

bool wf_is_broadcast(const uint8_t addr[6])
{
    static const uint8_t all[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    return memcmp(addr, all, 6) == 0;
}

const char *wf_security_name(uint8_t security)
{
    static const char *const names[WF_SEC__COUNT] = {
        "open", "WEP", "WPA", "WPA2", "WPA2/WPA3", "WPA3", "enterprise / other",
    };
    return security < WF_SEC__COUNT ? names[security] : "?";
}
