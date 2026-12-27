#pragma once

/*
 * Background scanning, independent of what's on screen: keeps the BLE
 * observer running and starts a Wi-Fi scan every SCANNER_WIFI_PERIOD_MS.
 * The scanners feed the classifier and the behaviour detectors, so
 * detection (including "following you") works on every screen.
 */

#include "esp_err.h"

#define SCANNER_WIFI_PERIOD_MS 4000
#define SCANNER_WIFI_STALL_MS  20000 /* restart a scan that never reported done */

/* Call after wifi_scan_init() and ble_scan_init(). */
esp_err_t scanner_start(void);
