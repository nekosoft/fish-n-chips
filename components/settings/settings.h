#pragma once

/*
 * Persistent settings (NVS namespace "fnc_settings").
 *
 *   screen_timeout  backlight off after SETTINGS_TIMEOUTS_S[i] seconds of
 *                   no input (0 = never); any press, or a new serious alert,
 *                   wakes it
 *   character    who lives on the home screen: the fish in its bowl (the
 *                default) or the night-market cat
 *   deauth       experimental deauth-flood detection, off by default.
 *                Off: no promiscuous capture at all. On: capture while
 *                Wi-Fi listens (alongside the scans with Radios on; with a
 *                channel hopper between scans on Wi-Fi only). Applies at
 *                once.
 *   deauth_seen  the experimental notice has been shown and accepted once
 *   radios       which radios listen (radios_t): off, on (both), Wi-Fi only
 *                or Bluetooth only. Off is the pet only: neither radio is
 *                started, nothing is detected and the battery lasts much
 *                longer. Off by default: a new or erased board listens to
 *                nothing until its owner turns the radios on. Applies at
 *                once (the scanner starts a radio the first time it is
 *                wanted). Older firmware stored a bool, `radios_off`: read
 *                once if `radios` isn't there yet.
 *   stakeout     surveillance mode: a dim screen that lights up when
 *                something is caught. Kept across restarts, so a day-long
 *                battery run carries on after a reset.
 *   run          the current or last surveillance run (minutes, battery,
 *                catches), saved every few minutes: after the battery dies,
 *                the next boot can say how long it lasted.
 *   mine         up to BEH_MINE_MAX devices the user chose to ignore (BLE
 *                addresses or Wi-Fi BSSIDs): their own tags, a neighbour's
 *                doorbell. Never alert, never "following". Stored raw on the
 *                board only; they never leave it.
 *   mine_ssid    up to SETTINGS_SSID_MAX Wi-Fi network names the user chose
 *                to ignore as evil twins (a big network built from mixed hardware)
 *                or deauth floods (a network that kicks its own clients a lot).
 *                Cleared together with `mine`.
 *
 * A sighting log is planned but not built; when it is, it defaults to off.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "behaviour.h"

#define SETTINGS_SSID_MAX 8

/* Screen timeout choices, seconds; 0 = never. */
#define SETTINGS_TIMEOUT_COUNT   4
#define SETTINGS_TIMEOUT_DEFAULT 1 /* 1 min */
extern const uint16_t SETTINGS_TIMEOUTS_S[SETTINGS_TIMEOUT_COUNT];

/* Which radios listen. */
typedef enum { RADIOS_OFF = 0, RADIOS_ON, RADIOS_WIFI, RADIOS_BT, RADIOS_COUNT } radios_t;
extern const char *const SETTINGS_RADIOS_NAMES[RADIOS_COUNT];
#define RADIOS_WIFI_ON(r) ((r) == RADIOS_ON || (r) == RADIOS_WIFI)
#define RADIOS_BT_ON(r)   ((r) == RADIOS_ON || (r) == RADIOS_BT)

/* Home-screen character. */
typedef enum { CHARACTER_CAT = 0, CHARACTER_FISH, CHARACTER_COUNT } character_t;
extern const char *const SETTINGS_CHARACTER_NAMES[CHARACTER_COUNT];

typedef struct {
    uint8_t screen_timeout; /* index into SETTINGS_TIMEOUTS_S */
    uint8_t character;      /* character_t */
    bool deauth;
    bool deauth_seen;
    bool stakeout;
    uint8_t radios; /* radios_t */
} settings_t;

typedef struct {
    uint16_t minutes;
    uint16_t catches;
    uint8_t battery; /* percent at the last save */
} settings_run_t;

/* Call after nvs_flash_init(). Loads values (defaults if absent) and pushes
 * the mine list to the behaviour detectors. */
esp_err_t settings_init(void);

const settings_t *settings_get(void);

/* Advance to the next screen-timeout choice (wraps). */
esp_err_t settings_cycle_screen_timeout(void);
/* Advance to the next home-screen character (wraps). */
esp_err_t settings_cycle_character(void);
esp_err_t settings_set_character(character_t c);
/* Turning it on also records that the notice has been seen. */
esp_err_t settings_set_deauth(bool on);
esp_err_t settings_set_stakeout(bool on);
esp_err_t settings_set_radios(radios_t r);

/* The stored surveillance run record (all zero if there never was one). */
const settings_run_t *settings_run(void);
esp_err_t settings_save_run(const settings_run_t *run);

/* Toggle `addr` (NimBLE order, or a BSSID) in the mine list; `cat` is what
 * it was recognised as (sig_category_t, 0 if unknown), kept so the list can
 * name it. *now_mine (optional) gets the new state. ESP_ERR_NO_MEM if full. */
esp_err_t settings_mine_toggle(const uint8_t addr[6], uint16_t cat, bool *now_mine);
/* Ignored devices plus ignored network names. */
size_t settings_mine_count(void);
/* Forget both lists. */
esp_err_t settings_mine_clear(void);

/* The ignored devices one by one, for a list: i < settings_mine_devices(). */
size_t settings_mine_devices(void);
void settings_mine_device(size_t i, uint8_t addr[6], uint16_t *cat);
esp_err_t settings_mine_remove_device(size_t i);

/* Toggle a network name in the ignored-networks list. *now_ignored (optional)
 * gets the new state. ESP_ERR_NO_MEM if the list is full. */
esp_err_t settings_ssid_toggle(const char *ssid, bool *now_ignored);
bool settings_ssid_ignored(const char *ssid);
/* The ignored network names one by one: i < settings_ssid_count(). */
size_t settings_ssid_count(void);
const char *settings_ssid_at(size_t i);
esp_err_t settings_ssid_remove(size_t i);
