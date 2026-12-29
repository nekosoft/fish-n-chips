#include "scanner.h"

#include <stdbool.h>

#include "behaviour.h"
#include "ble_scan.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wifi_scan.h"

static const char *TAG = "scanner";

#define WANT_WIFI 0x01
#define WANT_BLE  0x02

static volatile uint8_t s_want; /* WANT_*: written by scanner_set_radios(), read by the task */
static volatile bool s_deauth;  /* experimental deauth detection wanted (scanner_set_deauth) */
static TaskHandle_t s_task;

static void scanner_task(void *arg)
{
    (void)arg;
    bool wifi_ready = false, ble_ready = false;   /* initialised (once, never undone) */
    bool wifi_failed = false, ble_failed = false; /* init failed: that radio stays off until a restart */
    bool wifi_on = false, ble_running = false;
    bool capture = false, hop = false; /* what deauth detection is doing */
    int64_t last_wifi_us = 0;
    bool first = true;

    for (;;) {
        uint8_t want = s_want;

        /* Wi-Fi first: at boot it was always initialised before Bluetooth. */
        if ((want & WANT_WIFI) && !wifi_ready && !wifi_failed) {
            esp_err_t err = wifi_scan_init();
            wifi_failed = err != ESP_OK;
            wifi_ready = wifi_on = first = !wifi_failed;
            if (wifi_failed)
                ESP_LOGE(TAG, "Wi-Fi failed to start (%s); off until a restart", esp_err_to_name(err));
            else
                ESP_LOGI(TAG, "Wi-Fi ready, free internal heap %lu (lowest %lu)",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                         (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
        } else if ((want & WANT_WIFI) && wifi_ready && !wifi_on) {
            wifi_scan_set_enabled(true);
            wifi_on = first = true;
        } else if (!(want & WANT_WIFI) && wifi_on) {
            wifi_scan_set_enabled(false);
            behaviour_forget_wifi();
            wifi_on = false;
        }

        /* BLE host init can share the controller with Wi-Fi via coexistence. */
        if ((want & WANT_BLE) && !ble_ready && !ble_failed) {
            esp_err_t err = ble_scan_init();
            ble_failed = err != ESP_OK;
            ble_ready = !ble_failed;
            if (ble_failed)
                ESP_LOGE(TAG, "Bluetooth failed to start (%s); off until a restart", esp_err_to_name(err));
            else
                ESP_LOGI(TAG, "Bluetooth ready, free internal heap %lu (lowest %lu)",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                         (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
        }
        /* BLE can only start once the NimBLE host has synced with the
         * controller, a moment after boot: retry until it takes. */
        if ((want & WANT_BLE) && ble_ready && !ble_running) {
            ble_running = ble_scan_start() == ESP_OK;
            if (ble_running)
                ESP_LOGI(TAG, "BLE observer running");
        } else if (!(want & WANT_BLE) && ble_running) {
            ble_scan_stop();
            ble_scan_clear();
            behaviour_forget_ble();
            ble_running = false;
            ESP_LOGI(TAG, "BLE observer stopped");
        }

        /* Experimental deauth detection listens only while Wi-Fi does, and
         * hops channels between scans when Bluetooth isn't sharing the
         * radio (Radios on Wi-Fi only). */
        bool want_capture = s_deauth && wifi_on, want_hop = want_capture && !(want & WANT_BLE);
        if (want_capture != capture || want_hop != hop) {
            capture = want_capture;
            hop = want_hop;
            wifi_scan_set_deauth(capture, hop);
        }

        int64_t now = esp_timer_get_time();
        int64_t since = now - last_wifi_us;
        bool done = wifi_on && wifi_scan_done();
        /* The deauth hopper has the radio for a while after each scan. */
        if (wifi_on &&
            (first || (done && since >= (int64_t)SCANNER_WIFI_PERIOD_MS * 1000 && wifi_scan_hop_left_ms() == 0) ||
             (!done && since >= (int64_t)SCANNER_WIFI_STALL_MS * 1000))) {
            if (!first && !done)
                ESP_LOGW(TAG, "Wi-Fi scan stalled; restarting");
            wifi_scan_start();
            last_wifi_us = now;
            first = false;
        }
        /* A change of radios wakes it early. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ble_running ? 500 : 200));
    }
}

void scanner_set_deauth(bool on)
{
    s_deauth = on;
    if (s_task)
        xTaskNotifyGive(s_task);
}

esp_err_t scanner_set_radios(bool wifi, bool ble)
{
    s_want = (uint8_t)((wifi ? WANT_WIFI : 0) | (ble ? WANT_BLE : 0));
    ESP_LOGI(TAG, "radios: Wi-Fi %s, Bluetooth %s (free internal heap %lu)", wifi ? "on" : "off", ble ? "on" : "off",
             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    if (!s_task && s_want) {
        /* 4 KB: it runs the radios' first-time init, which ran on the
         * 4 KB main task before. */
        if (xTaskCreate(scanner_task, "scanner", 4096, NULL, 4, &s_task) != pdPASS)
            return ESP_ERR_NO_MEM;
    } else if (s_task) {
        xTaskNotifyGive(s_task);
    }
    return ESP_OK;
}
