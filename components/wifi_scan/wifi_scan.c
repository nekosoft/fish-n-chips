#include "wifi_scan.h"

#include <string.h>

#include "behaviour.h"
#include "classifier.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "wifi_scan";

static wifi_scan_entry_t s_results[WIFI_SCAN_MAX_RESULTS];
static size_t s_result_count = 0;
static bool s_done = false;
static volatile bool s_enabled = false; /* started, and not switched off since */
static SemaphoreHandle_t s_lock = NULL;

static void on_scan_done(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;

    /* Read the whole scan, not just what the results table holds: IDF lists
     * access points strongest first, so a cap here would drop the weak, far
     * ones before they were ever classified. wifi_ap_record_t is ~160 B in
     * IDF 5.5 and the esp_event task stack is ~2.3 KB, so use the heap. */
    if (!s_enabled) { /* the scan that switching Wi-Fi off stopped: drop it */
        esp_wifi_clear_ap_list();
        return;
    }
    uint16_t found = 0;
    esp_wifi_scan_get_ap_num(&found);
    uint16_t n = found < WIFI_SCAN_READ_MAX ? found : WIFI_SCAN_READ_MAX;
    wifi_ap_record_t *records = calloc(n ? n : 1, sizeof(wifi_ap_record_t));
    uint16_t *cats = calloc(n ? n : 1, sizeof(uint16_t));
    uint8_t *confs = calloc(n ? n : 1, sizeof(uint8_t));
    sig_match_t *matches = calloc(n ? n : 1, sizeof(sig_match_t));
    if (!records || !cats || !confs || !matches || esp_wifi_scan_get_ap_records(&n, records) != ESP_OK) {
        if (!records || !cats || !confs || !matches)
            ESP_LOGE(TAG, "scan done: out of memory for %u APs", n);
        esp_wifi_clear_ap_list(); /* harmless if get_ap_records already freed it */
        free(records);
        free(cats);
        free(confs);
        free(matches);
        return;
    }

    uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    uint16_t matched = 0;
    for (uint16_t i = 0; i < n; i++) {
        records[i].ssid[sizeof(records[i].ssid) - 1] = 0;
        sig_confidence_t conf;
        sig_category_t cat = classifier_wifi((const char *)records[i].ssid, records[i].bssid, &conf, &matches[i]);
        cats[i] = (uint16_t)cat;
        confs[i] = (uint8_t)conf;
        if (cat != SIG_CAT_NONE) {
            matched++;
            ESP_LOGI(TAG, "classified %s @ RSSI %d  ssid=\"%s\"", sig_labels[cat], records[i].rssi, records[i].ssid);
        }
    }

    /* Results table: every recognised AP first, then the strongest others. */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t k = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (uint16_t i = 0; i < n && k < WIFI_SCAN_MAX_RESULTS; i++) {
            if ((cats[i] != SIG_CAT_NONE) != (pass == 0))
                continue;
            wifi_scan_entry_t *e = &s_results[k++];
            strncpy(e->ssid, (const char *)records[i].ssid, WIFI_SSID_LEN - 1);
            e->ssid[WIFI_SSID_LEN - 1] = 0;
            memcpy(e->bssid, records[i].bssid, 6);
            e->rssi = records[i].rssi;
            e->channel = records[i].primary;
            e->auth = records[i].authmode;
            e->last_seen_ms = now;
            e->category = cats[i];
            e->confidence = confs[i];
            e->match_entry = matches[i].entry;
            e->match_alt = matches[i].alt;
        }
    }
    s_result_count = k;
    s_done = true;
    xSemaphoreGive(s_lock);

    /* Evil-twin check over the whole scan. Static: this handler runs on the
     * small esp_event task stack (see above), and only one runs at a time. */
    static beh_ap_t aps[WIFI_SCAN_READ_MAX];
    for (uint16_t i = 0; i < n; i++)
        aps[i] = (beh_ap_t){.ssid = (const char *)records[i].ssid,
                            .bssid = records[i].bssid,
                            .open = records[i].authmode == WIFI_AUTH_OPEN,
                            .rssi = records[i].rssi,
                            .channel = records[i].primary};
    behaviour_wifi_scan(aps, n, now);
    free(records);
    free(cats);
    free(confs);
    free(matches);
    if (found > n)
        ESP_LOGW(TAG, "scan found %u APs; the weakest %u were not examined", found, found - n);
    ESP_LOGD(TAG, "scan done: %u APs, %u recognised", n, matched);
}

/* Errors are returned rather than fatal: the scanner may start Wi-Fi long
 * after boot, and then a failure should leave Wi-Fi off, not crash. */
esp_err_t wifi_scan_init(void)
{
    SemaphoreHandle_t lock = xSemaphoreCreateMutex();
    if (!lock)
        return ESP_ERR_NO_MEM;

    esp_err_t err = esp_netif_init();
    if (err != ESP_OK)
        return err;
    /* It's fine if the default event loop already exists; the espnow module may have created it. */
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
        return err;

    if (!esp_netif_create_default_wifi_sta())
        return ESP_ERR_NO_MEM;

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&cfg);
    if (err == ESP_OK)
        err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err == ESP_OK)
        err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK)
        err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, on_scan_done, NULL);
    if (err == ESP_OK)
        err = esp_wifi_start();
    if (err != ESP_OK)
        return err;
    s_lock = lock;
    s_enabled = true;

    ESP_LOGI(TAG, "wifi init OK");
    return ESP_OK;
}

esp_err_t wifi_scan_start(void)
{
    ESP_LOGD(TAG, "wifi_scan_start: entering");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_done = false;
    xSemaphoreGive(s_lock);

    /* Passive: listen for beacons on each channel and send nothing. An
     * active scan broadcasts probe requests carrying the board's fixed
     * factory MAC, which would let anyone sniffing them follow it around.
     * scan_time left at 0 = IDF defaults (360 ms a channel when passive, so
     * a sweep takes about 10 s with Bluetooth sharing the radio): beacons come every ~100 ms, and with
     * Bluetooth enabled IDF wants the defaults because coexistence
     * time-slices the radio. */
    wifi_scan_config_t sc = {
        .ssid = NULL,
        .bssid = NULL,
        .channel = 0,
        .show_hidden = true,
        .scan_type = WIFI_SCAN_TYPE_PASSIVE,
    };
    esp_err_t rc = esp_wifi_scan_start(&sc, false);
    ESP_LOGD(TAG, "wifi_scan_start: esp_wifi_scan_start returned %d", rc);
    return rc;
}

size_t wifi_scan_get_results(wifi_scan_entry_t *out, size_t max)
{
    if (!s_lock) /* never started: radios off */
        return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n = s_result_count < max ? s_result_count : max;
    memcpy(out, s_results, n * sizeof(wifi_scan_entry_t));
    xSemaphoreGive(s_lock);
    return n;
}

void wifi_scan_set_enabled(bool on)
{
    if (!s_lock || on == s_enabled) /* never started, or already so */
        return;
    s_enabled = on;
    if (on) {
        ESP_LOGI(TAG, "Wi-Fi on");
        return;
    }
    /* Only the scanning stops; the driver stays started. Stopping it
     * (esp_wifi_stop) and starting it again allocates afresh, and on the
     * board in a busy place that failed for want of internal RAM. Not
     * connected and not scanning, Wi-Fi asks for no radio time. */
    esp_wifi_scan_stop();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_result_count = 0;
    s_done = false;
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "Wi-Fi off");
}

bool wifi_scan_done(void)
{
    if (!s_lock)
        return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool d = s_done;
    xSemaphoreGive(s_lock);
    return d;
}
