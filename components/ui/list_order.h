#pragma once

/*
 * Row order for the ALERT / SNIFF lists, and SNIFF's sort and filter modes.
 * Pure C (no ESP-IDF) so the host tests can check it.
 *
 * Every mode keeps the same groups in the same order: behaviour alerts,
 * then matches by severity (and network-name rows), then unmatched
 * devices, with ignored ones last. The mode only orders rows within a
 * group, or leaves one radio out.
 */

#include <stdbool.h>

typedef enum {
    SNIFF_STRONGEST, /* strongest signal first: the default, and ALERT's order */
    SNIFF_WEAKEST,
    SNIFF_AZ,
    SNIFF_ZA,
    SNIFF_WIFI_ONLY, /* strongest first */
    SNIFF_BT_ONLY,   /* strongest first */
    SNIFF_MODE_COUNT
} sniff_mode_t;

typedef struct {
    int group;        /* higher sorts first; see the comment above */
    int rssi;         /* 0 for rows without one (behaviour alerts, network names) */
    const char *name; /* what the row shows: match label, name, SSID */
    bool unnamed;     /* no name to sort by (a bare address, <hidden>): after the named ones, by signal */
    bool wifi;        /* Wi-Fi device or network-name row */
    bool bt;          /* Bluetooth device */
} list_key_t;

/* Short label for the mode row, at most 15 characters (the v1.1 row). */
const char *sniff_mode_label(sniff_mode_t m);

/* False if the mode leaves this row out. */
bool sniff_mode_keeps(sniff_mode_t m, const list_key_t *k);

/* < 0 if `a` goes above `b`, > 0 if below, 0 if either order will do. */
int list_key_cmp(sniff_mode_t m, const list_key_t *a, const list_key_t *b);
