#include "scanner.h"

#include <stdbool.h>

#include "ble_scan.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wifi_scan.h"

static const char *TAG = "scanner";

static void scanner_task(void *arg)
{
    (void)arg;
    bool ble_running = false;
    int64_t last_wifi_us = 0;
    bool first = true;

    for (;;) {
        /* BLE can only start once the NimBLE host has synced with the
         * controller, a moment after boot: retry until it takes. */
        if (!ble_running) {
            ble_running = ble_scan_start() == ESP_OK;
            if (ble_running)
                ESP_LOGI(TAG, "BLE observer running");
        }

        int64_t now = esp_timer_get_time();
        int64_t since = now - last_wifi_us;
        bool done = wifi_scan_done();
        if (first || (done && since >= (int64_t)SCANNER_WIFI_PERIOD_MS * 1000) ||
            since >= (int64_t)SCANNER_WIFI_STALL_MS * 1000) {
            if (!first && !done)
                ESP_LOGW(TAG, "Wi-Fi scan stalled; restarting");
            wifi_scan_start();
            last_wifi_us = now;
            first = false;
        }
        vTaskDelay(pdMS_TO_TICKS(ble_running ? 500 : 200));
    }
}

esp_err_t scanner_start(void)
{
    return xTaskCreate(scanner_task, "scanner", 3072, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
