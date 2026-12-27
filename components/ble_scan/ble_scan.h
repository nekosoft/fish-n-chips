#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "remoteid.h"

#define BLE_SCAN_MAX_RESULTS 32
#define BLE_NAME_LEN         24
#define BLE_ADV_MAX          31 /* a legacy advert's payload; longer ones are cut to this */

/* ble_scan_entry_t.flags */
#define BLE_ENTRY_EXTENDED 0x01 /* last heard as a Bluetooth 5 extended advert */
#define BLE_ENTRY_CODED    0x02 /* ...on the long-range (coded) PHY */

typedef struct {
    uint8_t addr[6];
    uint8_t addr_type;
    int8_t rssi;
    char name[BLE_NAME_LEN];
    uint32_t last_seen_ms;
    uint32_t first_seen_ms;
    uint32_t cat_seen_ms; /* when an advert last matched `category` */
    uint8_t match_entry;  /* sig_match_t of the match: why it got its label */
    uint8_t match_alt;
    uint8_t flags;    /* BLE_ENTRY_* */
    uint8_t adv_full; /* length of that advert on air; adv_len is what we kept */
    uint8_t adv_len;
    uint8_t adv[BLE_ADV_MAX]; /* the advert behind the label; the latest one if unclassified */
    uint16_t category;        /* sig_category_t cast; 0 = unclassified */
    uint8_t confidence;       /* sig_confidence_t of the match; meaningless if unclassified */
} ble_scan_entry_t;

/* Initialise NimBLE host once; does not start scanning. */
esp_err_t ble_scan_init(void);

/* Start/stop a passive observer scan. On a chip with Bluetooth 5 (the S3)
 * it also hears extended adverts and the long-range coded PHY. */
esp_err_t ble_scan_start(void);
esp_err_t ble_scan_stop(void);

/* Snapshot current result table. Returns number copied. */
size_t ble_scan_get_results(ble_scan_entry_t *out, size_t max);

/* Drone Remote ID decoded from a device's adverts so far. A drone sends
 * its identity, position and pilot position in separate adverts, so this
 * fills in over a few seconds. Returns false if `addr` has sent none.
 * `age_ms` (optional) is the time since its last Remote ID advert. Up to
 * BLE_SCAN_MAX_DRONES are tracked; the one heard longest ago is dropped. */
#define BLE_SCAN_MAX_DRONES 4
bool ble_scan_get_remoteid(const uint8_t addr[6], remoteid_t *out, uint32_t *age_ms);

/* Reset the results table. */
void ble_scan_clear(void);
