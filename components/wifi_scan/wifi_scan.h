#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/* Results table the UI reads. */
#define WIFI_SCAN_MAX_RESULTS 32
/* Access points read and classified per scan. More than the table holds on
 * purpose: IDF lists them strongest first, and the one that matters (a
 * camera across the street) is often among the weakest. */
#define WIFI_SCAN_READ_MAX 96
#define WIFI_SSID_LEN      33

typedef struct {
    char ssid[WIFI_SSID_LEN];
    uint8_t bssid[6];
    int8_t rssi;
    uint8_t channel;
    uint8_t auth;
    uint32_t last_seen_ms; /* when the scan that reported this AP finished */
    uint16_t category;     /* sig_category_t cast; 0 = unclassified */
    uint8_t confidence;    /* sig_confidence_t of the match; meaningless if unclassified */
    uint8_t match_entry;   /* sig_match_t of the match: why it got its label */
    uint8_t match_alt;
} wifi_scan_entry_t;

/* Initialises the Wi-Fi driver in STA mode without connecting.
 * Safe to call once at boot — scanning is started on demand. */
esp_err_t wifi_scan_init(void);

/* Wi-Fi switched off (esp_wifi_stop: the radio is Bluetooth's alone, and
 * the results are forgotten) or back on (esp_wifi_start). Only once
 * wifi_scan_init() has run; call it from the task that starts scans. */
void wifi_scan_set_enabled(bool on);

/* Kick off a non-blocking passive scan (listens only, sends nothing). */
esp_err_t wifi_scan_start(void);

/* Fills `out` with up to `max` entries from the latest completed scan:
 * every recognised access point first, then the strongest of the rest.
 * Returns the number copied. */
size_t wifi_scan_get_results(wifi_scan_entry_t *out, size_t max);

/* True once the latest scan has finished. Clears on next wifi_scan_start(). */
bool wifi_scan_done(void);
