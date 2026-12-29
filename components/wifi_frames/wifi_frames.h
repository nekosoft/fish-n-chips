#pragma once

/* 802.11 management-frame parser, for promiscuous capture.
 *
 * Reads what the deauth detector needs from a raw frame: the frame control
 * (type, subtype), the three addresses, the reason code of a deauth or
 * disassociation, and a beacon's network name and security (RSN element,
 * the older WPA vendor element, or just the privacy bit).
 *
 * Pure: no ESP-IDF, no allocation, no globals, so it is cheap enough for
 * the Wi-Fi driver's capture callback. Every read is bounded by `len`.
 * Host-tested in tests/host/test_wifi_frames.c. `len` never includes the
 * 4-byte frame check sequence (the caller strips it).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WF_HEADER_LEN 24 /* frame control, duration, addr1-3, sequence */
#define WF_SSID_LEN   33

/* Frame types (frame control bits 2-3). */
#define WF_TYPE_MGMT 0
#define WF_TYPE_CTRL 1
#define WF_TYPE_DATA 2

/* Management subtypes (frame control bits 4-7). */
#define WF_SUBTYPE_PROBE_REQ 0x4
#define WF_SUBTYPE_BEACON    0x8
#define WF_SUBTYPE_DISASSOC  0xA
#define WF_SUBTYPE_DEAUTH    0xC

typedef struct {
    uint8_t type;    /* WF_TYPE_* */
    uint8_t subtype; /* WF_SUBTYPE_* for management frames */
    bool protected_frame;
    uint8_t addr1[6]; /* receiver (ff:ff:ff:ff:ff:ff = everyone) */
    uint8_t addr2[6]; /* sender */
    uint8_t addr3[6]; /* BSSID, for management frames */
    uint16_t reason;  /* deauth / disassoc reason code; 0 if not one or too short */
} wf_header_t;

typedef enum {
    WF_SEC_OPEN = 0,
    WF_SEC_WEP,
    WF_SEC_WPA,
    WF_SEC_WPA2,
    WF_SEC_WPA2_WPA3,
    WF_SEC_WPA3,
    WF_SEC_ENTERPRISE, /* 802.1X, or an AKM this parser doesn't name */
    WF_SEC__COUNT
} wf_security_t;

typedef struct {
    char ssid[WF_SSID_LEN]; /* NUL-terminated; "" when hidden */
    bool hidden;            /* zero-length or all-zero SSID */
    uint8_t security;       /* wf_security_t */
    bool pmf_capable;       /* RSN capabilities: protected management frames supported */
    bool pmf_required;      /* ... and required: clients ignore unprotected deauths */
} wf_beacon_t;

/* Frame control and addresses. False if the frame is shorter than a
 * management header. */
bool wf_parse_header(const uint8_t *frame, size_t len, wf_header_t *out);

/* Network name and security of a beacon (or probe response: same body).
 * False if it isn't long enough to have the fixed fields. A truncated or
 * malformed element list stops the walk; what was read before it stays. */
bool wf_parse_beacon(const uint8_t *frame, size_t len, wf_beacon_t *out);

bool wf_is_broadcast(const uint8_t addr[6]);

/* "WPA2", "open", ... */
const char *wf_security_name(uint8_t security);
