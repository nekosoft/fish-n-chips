#pragma once

/*
 * Background scanning, independent of what's on screen: keeps the BLE
 * observer running and starts a Wi-Fi scan every SCANNER_WIFI_PERIOD_MS,
 * for whichever radios the Radios setting wants. The scanners feed the
 * classifier and the behaviour detectors, so detection (including
 * "following you") works on every screen.
 *
 * The scanner task owns the radios: it initialises each one the first
 * time it is wanted (nothing at all while both are off, as at boot with
 * Radios off), then switches it on and off without ever shutting NimBLE
 * or the Wi-Fi driver down. A radio switched off forgets what it heard.
 * It also switches experimental deauth detection's capture on and off
 * with Wi-Fi, and its channel hopper (between scans, Wi-Fi only).
 */

#include <stdbool.h>

#include "esp_err.h"

#define SCANNER_WIFI_PERIOD_MS 4000
#define SCANNER_WIFI_STALL_MS  20000 /* restart a scan that never reported done */

/* Which radios to listen with; applies within a moment. Starts the
 * scanner task the first time a radio is wanted. Call from one task at a
 * time (boot, then the UI). */
esp_err_t scanner_set_radios(bool wifi, bool ble);

/* Experimental deauth detection: capture while Wi-Fi listens, plus the
 * channel hopper when Bluetooth is off. Applies within a moment. */
void scanner_set_deauth(bool on);
