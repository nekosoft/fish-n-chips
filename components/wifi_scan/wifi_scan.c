#include "wifi_scan.h"

#include <string.h>

#include "behaviour.h"
#include "classifier.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "wifi_frames.h"

static const char *TAG = "wifi_scan";

static wifi_scan_entry_t s_results[WIFI_SCAN_MAX_RESULTS];
static size_t s_result_count = 0;
static bool s_done = false;
static volatile bool s_enabled = false; /* started, and not switched off since */
static SemaphoreHandle_t s_lock = NULL;

/* ---------- promiscuous capture ----------
 * Experimental deauth detection, off unless the setting turns it on: then
 * management frames only (the radio drops data frames before they reach
 * us), received alongside the IDF scan, and with Radios on Wi-Fi only
 * also from our own channel hopper between scans. The board still transmits nothing. Off,
 * there is no capture task, no queue and promiscuous mode stays off.
 *
 * What the radio is doing decides how listening time is credited to the
 * deauth detector: a sweep's time is shared evenly over channels 1-13 when
 * it finishes, each hopper stop is credited as it ends, and between scans
 * the channel the radio is parked on gets the wait. */

typedef enum { PHASE_IDLE = 0, PHASE_SCAN, PHASE_HOP, PHASE__COUNT } phase_t;

/* What the capture callback hands the capture task: a few fields of one
 * management frame. */
typedef struct {
    uint8_t subtype; /* WF_SUBTYPE_* */
    int8_t rssi;
    uint8_t channel;
    uint8_t security; /* beacons: wf_security_t */
    bool pmf_required;
    uint8_t addr1[6], addr2[6], addr3[6];
    char ssid[WF_SSID_LEN]; /* beacons */
} cap_frame_t;

#define CAP_QUEUE_LEN   32
#define CAP_BEACON_ROOM (CAP_QUEUE_LEN / 4) /* beacons wait for this much room: deauths go first */
#define CAP_LOG_MS      30000u              /* the per-channel counts, at INFO */
#define CAP_STACK       3584

enum { CNT_BEACON, CNT_DEAUTH, CNT_DISASSOC, CNT__COUNT };

static QueueHandle_t s_cap_q;
static TaskHandle_t s_cap_task;
static volatile bool s_cap_stop; /* the capture task is to delete the queue and itself */
static volatile bool s_capture;  /* capture is running */
static bool s_want_capture;      /* deauth detection is on */
static volatile phase_t s_phase;
static bool s_hop;                 /* hop between scans (Bluetooth is off) */
static bool s_capture_blocks_scan; /* the IDF scan refused to start with capture on */
static uint16_t s_ap_channels;     /* bit n: the last scan heard an access point on channel n */
static uint32_t s_scan_start_ms;   /* PHASE_SCAN: when the sweep started */
static uint32_t s_sweep_ms;        /* a finished sweep's time, for the capture task to credit */
static uint8_t s_park_ch;          /* PHASE_IDLE: the channel the radio sits on, since s_park_ms */
static uint32_t s_park_ms;
static uint8_t s_hop_ch; /* PHASE_HOP: this stop, since s_hop_ms, until s_hop_next_ms */
static uint32_t s_hop_ms, s_hop_next_ms, s_hop_until_ms;

/* For the spike questions: frames seen per channel (0 = other) and what the
 * radio was doing, and the time credited. Written by the capture callback
 * without a lock, so roughly right, which is all a log line needs. */
static uint32_t s_count[PHASE__COUNT][BEH_DEAUTH_CHANNELS + 1][CNT__COUNT];
static uint32_t s_heard_ms[PHASE__COUNT][BEH_DEAUTH_CHANNELS + 1];
static uint32_t s_dropped;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* Listening time to the detector and the log. Not with s_lock held. */
static void credit(phase_t phase, uint8_t ch, uint32_t ms, uint32_t now)
{
    if (!s_capture || ch == 0 || ch > BEH_DEAUTH_CHANNELS || ms == 0)
        return;
    s_heard_ms[phase][ch] += ms;
    behaviour_wifi_listened(ch, ms, now);
}

/* Runs on the Wi-Fi driver's task: parse, copy, queue without waiting.
 * No logging, no locks, no allocation. */
static void on_frame(void *buf, wifi_promiscuous_pkt_type_t type)
{
    if (type != WIFI_PKT_MGMT || !s_cap_q)
        return;
    const wifi_promiscuous_pkt_t *pkt = buf;
    size_t len = pkt->rx_ctrl.sig_len > 4 ? pkt->rx_ctrl.sig_len - 4 : 0; /* without the FCS */
    wf_header_t h;
    if (!wf_parse_header(pkt->payload, len, &h))
        return;
    int cnt = h.subtype == WF_SUBTYPE_BEACON     ? CNT_BEACON
              : h.subtype == WF_SUBTYPE_DEAUTH   ? CNT_DEAUTH
              : h.subtype == WF_SUBTYPE_DISASSOC ? CNT_DISASSOC
                                                 : -1;
    if (cnt < 0)
        return;
    uint8_t ch = pkt->rx_ctrl.channel;
    s_count[s_phase][ch <= BEH_DEAUTH_CHANNELS ? ch : 0][cnt]++;
    /* A protected deauth (PMF) can't be forged without the network's keys. */
    if (h.protected_frame || (cnt == CNT_BEACON && uxQueueSpacesAvailable(s_cap_q) < CAP_BEACON_ROOM))
        return;
    cap_frame_t f = {.subtype = h.subtype, .rssi = pkt->rx_ctrl.rssi, .channel = ch};
    memcpy(f.addr1, h.addr1, 6);
    memcpy(f.addr2, h.addr2, 6);
    memcpy(f.addr3, h.addr3, 6);
    if (cnt == CNT_BEACON) {
        wf_beacon_t b;
        if (!wf_parse_beacon(pkt->payload, len, &b))
            return;
        memcpy(f.ssid, b.ssid, sizeof(f.ssid));
        f.security = b.security;
        f.pmf_required = b.pmf_required;
    }
    if (xQueueSend(s_cap_q, &f, 0) != pdTRUE)
        s_dropped++;
}

/* Called with s_lock held: hop from now until BEH_DEAUTH_HOP_MS from now,
 * carrying on round the channels from where the last round stopped. */
static void hop_begin(uint32_t now)
{
    s_phase = PHASE_HOP;
    if (s_hop_ch == 0 || s_hop_ch > BEH_DEAUTH_CHANNELS)
        s_hop_ch = BEH_DEAUTH_CHANNELS; /* the first stop is channel 1 */
    s_hop_ms = s_hop_next_ms = now;
    s_hop_until_ms = now + BEH_DEAUTH_HOP_MS;
}

/* Hopping: the next hopper stop once the current one is over. Also
 * credits a finished sweep (here, not on the small esp_event stack).
 * Returns how long until it wants to run again. */
static uint32_t hop_step(uint32_t now)
{
    uint8_t done_ch = 0;
    uint32_t done_ms = 0, wait = 500;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint32_t sweep_ms = s_sweep_ms;
    s_sweep_ms = 0;
    if (s_phase == PHASE_HOP && (int32_t)(now - s_hop_next_ms) >= 0) {
        done_ch = s_hop_ch;
        done_ms = now - s_hop_ms;
        if (!s_hop || (int32_t)(now - s_hop_until_ms) >= 0) {
            s_phase = PHASE_IDLE; /* the scanner starts the next IDF scan */
            s_park_ch = s_hop_ch;
            s_park_ms = now;
        } else {
            s_hop_ch = s_hop_ch % BEH_DEAUTH_CHANNELS + 1;
            esp_wifi_set_channel(s_hop_ch, WIFI_SECOND_CHAN_NONE);
            s_hop_ms = now;
            wait = (s_ap_channels >> s_hop_ch) & 1 ? BEH_DEAUTH_HOP_AP_DWELL_MS : BEH_DEAUTH_HOP_DWELL_MS;
            s_hop_next_ms = now + wait;
        }
    } else if (s_phase == PHASE_HOP) {
        wait = s_hop_next_ms - now;
    }
    xSemaphoreGive(s_lock);
    credit(PHASE_HOP, done_ch, done_ms, now);
    for (uint8_t ch = 1; ch <= BEH_DEAUTH_CHANNELS && sweep_ms; ch++)
        credit(PHASE_SCAN, ch, sweep_ms / BEH_DEAUTH_CHANNELS, now);
    return wait;
}

static void log_counts(void)
{
    static const char *const phase_names[PHASE__COUNT] = {"idle", "scan", "hop"};
    for (int ch = 0; ch <= BEH_DEAUTH_CHANNELS; ch++)
        for (int p = 0; p < PHASE__COUNT; p++) {
            const uint32_t *c = s_count[p][ch];
            if (c[CNT_BEACON] || c[CNT_DEAUTH] || c[CNT_DISASSOC] || s_heard_ms[p][ch])
                ESP_LOGI(TAG, "capture ch%-2d %-4s %6lu ms: %5lu beacon %4lu deauth %4lu disassoc", ch, phase_names[p],
                         (unsigned long)s_heard_ms[p][ch], (unsigned long)c[CNT_BEACON], (unsigned long)c[CNT_DEAUTH],
                         (unsigned long)c[CNT_DISASSOC]);
        }
    ESP_LOGI(TAG, "capture: last %u s, deauth %s, %lu frames dropped%s", CAP_LOG_MS / 1000,
             s_hop ? "on, hopping" : "on", (unsigned long)s_dropped,
             s_capture_blocks_scan ? ", capture paused during scans (scan refused it)" : "");
    memset(s_count, 0, sizeof(s_count));
    memset(s_heard_ms, 0, sizeof(s_heard_ms));
    s_dropped = 0;
}

/* Drains the capture queue into the deauth detector, runs the hopper, and
 * logs the counts, until capture_stop(). */
static void capture_task(void *arg)
{
    (void)arg;
    uint32_t log_ms = now_ms();
    cap_frame_t f;
    while (!s_cap_stop) {
        uint32_t wait = hop_step(now_ms());
        if (xQueueReceive(s_cap_q, &f, pdMS_TO_TICKS(wait)) == pdTRUE) {
            uint32_t now = now_ms();
            if (f.subtype == WF_SUBTYPE_BEACON) {
                beh_beacon_t b = {.bssid = f.addr3,
                                  .ssid = f.ssid,
                                  .rssi = f.rssi,
                                  .channel = f.channel,
                                  .security = f.security,
                                  .pmf_required = f.pmf_required};
                behaviour_wifi_beacon(&b, now);
            } else {
                beh_deauth_t d = {
                    .addr1 = f.addr1, .addr2 = f.addr2, .addr3 = f.addr3, .rssi = f.rssi, .channel = f.channel};
                behaviour_wifi_deauth(&d, now);
            }
        }
        if (now_ms() - log_ms >= CAP_LOG_MS) {
            log_ms = now_ms();
            log_counts();
        }
    }
    QueueHandle_t q = s_cap_q;
    s_cap_q = NULL;
    vQueueDelete(q);
    s_cap_task = NULL;
    vTaskDelete(NULL);
}

/* Promiscuous mode off; the capture task notices within one wait (at most
 * a hopper stop or 500 ms) and frees the queue and itself. */
static void capture_stop(void)
{
    if (!s_capture)
        return;
    esp_wifi_set_promiscuous(false);
    s_capture = false;
    s_cap_stop = true;
}

static esp_err_t capture_start(void)
{
    if (s_capture)
        return ESP_OK;
    for (int i = 0; i < 100 && s_cap_task; i++) /* a stop still finishing */
        vTaskDelay(pdMS_TO_TICKS(10));
    if (s_cap_task)
        return ESP_ERR_INVALID_STATE;
    memset(s_count, 0, sizeof(s_count));
    memset(s_heard_ms, 0, sizeof(s_heard_ms));
    s_dropped = 0;
    s_cap_stop = false;
    s_cap_q = xQueueCreate(CAP_QUEUE_LEN, sizeof(cap_frame_t));
    if (!s_cap_q)
        return ESP_ERR_NO_MEM;
    if (xTaskCreate(capture_task, "wifi_cap", CAP_STACK, NULL, 4, &s_cap_task) != pdPASS) {
        vQueueDelete(s_cap_q);
        s_cap_q = NULL;
        return ESP_ERR_NO_MEM;
    }
    wifi_promiscuous_filter_t filter = {.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT};
    esp_err_t err = esp_wifi_set_promiscuous_filter(&filter);
    if (err == ESP_OK)
        err = esp_wifi_set_promiscuous_rx_cb(on_frame);
    if (err == ESP_OK)
        err = esp_wifi_set_promiscuous(true);
    if (err != ESP_OK) {
        s_cap_stop = true; /* the task cleans up */
        return err;
    }
    s_capture = true;
    return ESP_OK;
}

void wifi_scan_set_deauth(bool capture, bool hop)
{
    hop = capture && hop;
    behaviour_set_deauth_hopping(hop);
    s_want_capture = capture;
    if (!s_lock) { /* radios off, or before wifi_scan_init() (which starts capture if wanted) */
        s_hop = hop;
        return;
    }
    if (!capture) {
        s_hop = false; /* the hopper stops at the end of its stop */
        capture_stop();
    } else {
        esp_err_t err = capture_start();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "promiscuous capture failed to start: %s", esp_err_to_name(err));
            return;
        }
    }
    uint32_t now = now_ms(), parked_ms = 0;
    uint8_t park_ch = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_hop = hop;
    if (hop && s_phase == PHASE_IDLE) { /* start hopping now, not after the next scan */
        park_ch = s_park_ch;
        parked_ms = now - s_park_ms;
        hop_begin(now);
    }
    xSemaphoreGive(s_lock);
    credit(PHASE_IDLE, park_ch, parked_ms, now);
    ESP_LOGI(TAG, "deauth detection (experimental) %s", !capture ? "off" : hop ? "on, hopping" : "on");
}

uint32_t wifi_scan_hop_left_ms(void)
{
    if (!s_lock)
        return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int32_t left = s_phase == PHASE_HOP ? (int32_t)(s_hop_until_ms - now_ms()) : 0;
    xSemaphoreGive(s_lock);
    return left > 0 ? (uint32_t)left : 0;
}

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
        if (s_capture_blocks_scan && s_capture)
            esp_wifi_set_promiscuous(true);
        free(records);
        free(cats);
        free(confs);
        free(matches);
        return;
    }

    uint32_t now = now_ms();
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
    /* Capture: the sweep's time goes to every channel alike (IDF doesn't
     * say how it was split; with Bluetooth sharing the radio it is more
     * than Wi-Fi really had, so rates come out low rather than high), then
     * hop (Bluetooth off) or sit where the radio is until the next scan. */
    uint16_t ap_channels = 0;
    for (uint16_t i = 0; i < n; i++)
        if (records[i].primary <= BEH_DEAUTH_CHANNELS)
            ap_channels |= 1u << records[i].primary;
    s_ap_channels = ap_channels;
    s_sweep_ms = s_phase == PHASE_SCAN ? now - s_scan_start_ms : 0;
    wifi_second_chan_t second;
    if (esp_wifi_get_channel(&s_park_ch, &second) != ESP_OK)
        s_park_ch = 0;
    s_park_ms = now;
    if (s_hop)
        hop_begin(now);
    else
        s_phase = PHASE_IDLE;
    xSemaphoreGive(s_lock);
    if (s_capture_blocks_scan && s_capture)
        esp_wifi_set_promiscuous(true);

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

    /* Capture (experimental deauth detection, only if the setting is on)
     * is receive-only; without it the scans still work. */
    esp_err_t cap = s_want_capture ? capture_start() : ESP_OK;
    if (cap != ESP_OK)
        ESP_LOGE(TAG, "promiscuous capture failed to start: %s", esp_err_to_name(cap));

    ESP_LOGI(TAG, "wifi init OK");
    return ESP_OK;
}

esp_err_t wifi_scan_start(void)
{
    ESP_LOGD(TAG, "wifi_scan_start: entering");
    uint32_t now = now_ms(), parked_ms = 0, hopped_ms = 0;
    uint8_t park_ch = 0, hop_ch = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_done = false;
    if (s_phase == PHASE_IDLE) {
        park_ch = s_park_ch;
        parked_ms = now - s_park_ms;
    } else if (s_phase == PHASE_HOP) { /* cut short (a stalled scan's restart) */
        hop_ch = s_hop_ch;
        hopped_ms = now - s_hop_ms;
    }
    s_phase = PHASE_SCAN;
    s_scan_start_ms = now;
    xSemaphoreGive(s_lock);
    credit(PHASE_IDLE, park_ch, parked_ms, now);
    credit(PHASE_HOP, hop_ch, hopped_ms, now);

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
    /* Whether IDF scans with promiscuous capture on is what the spike has
     * to find out. If it refuses, capture pauses for every scan from then
     * on (and listens between them), so the network list never suffers. */
    if (s_capture_blocks_scan && s_capture)
        esp_wifi_set_promiscuous(false);
    esp_err_t rc = esp_wifi_scan_start(&sc, false);
    if (rc != ESP_OK && !s_capture_blocks_scan && s_capture) {
        ESP_LOGW(TAG, "scan refused with capture on (%s); capture pauses during scans", esp_err_to_name(rc));
        s_capture_blocks_scan = true;
        esp_wifi_set_promiscuous(false);
        rc = esp_wifi_scan_start(&sc, false);
    }
    if (rc != ESP_OK && s_capture_blocks_scan && s_capture)
        esp_wifi_set_promiscuous(true);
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
