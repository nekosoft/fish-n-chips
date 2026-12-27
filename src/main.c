/*
 * fish-n-chips: a pocket surveillance and tracker detector for LilyGo
 * T-Display boards. It listens to Bluetooth LE and 2.4 GHz Wi-Fi, sends
 * nothing, and tells you through a fish (or a cat) what's watching.
 *
 * Author: Yianna Paris, aka punk_fairybread.
 *
 * Copyright (C) 2026 Yianna Paris
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "esp_log.h"
#include "nvs_flash.h"

#include "board.h"
#include "display.h"
#include "input.h"
#include "wifi_scan.h"
#include "ble_scan.h"
#include "behaviour.h"
#include "settings.h"
#include "scanner.h"
#include "ui.h"

static const char *TAG = "main";

static void nvs_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void app_main(void)
{
    ESP_LOGI(TAG, "fish-n-chips boot");

    nvs_init();
    behaviour_init();
    ESP_ERROR_CHECK(settings_init()); /* orientation + "mine" list, before anything uses them */

    bool upside_down = BOARD_UPSIDE_DOWN; /* fixed per board, not a setting */
    ESP_ERROR_CHECK(display_init(upside_down));
    ESP_ERROR_CHECK(input_init(upside_down));

    if (settings_get()->radios_off) {
        /* Pet only: neither radio is powered up, so nothing is heard and
         * nothing is detected, and the battery lasts much longer. */
        ESP_LOGI(TAG, "radios off");
    } else {
        ESP_ERROR_CHECK(wifi_scan_init());

        /* BLE host init can share the controller with Wi-Fi via coexistence. */
        ESP_ERROR_CHECK(ble_scan_init());

        /* Keep both radios scanning in the background, whatever is on screen. */
        ESP_ERROR_CHECK(scanner_start());
    }

    ESP_ERROR_CHECK(ui_start());

    ESP_LOGI(TAG, "boot complete");
}
