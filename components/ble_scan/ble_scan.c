#include "ble_scan.h"

#include <string.h>

#include "behaviour.h"
#include "classifier.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "esp_nimble_hci.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include "host/util/util.h"

static const char *TAG = "ble_scan";

static ble_scan_entry_t s_results[BLE_SCAN_MAX_RESULTS];
static size_t s_count = 0;
static SemaphoreHandle_t s_lock = NULL;
static bool s_initialised = false;
static bool s_scanning = false;

/* Remote ID is kept beside the results table, not in it: it is large and
 * only drones have it. */
static struct {
    bool used;
    uint8_t addr[6];
    uint32_t last_ms;
    remoteid_t rid;
} s_drones[BLE_SCAN_MAX_DRONES];

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static int find_or_add(const uint8_t addr[6])
{
    for (size_t i = 0; i < s_count; i++) {
        if (memcmp(s_results[i].addr, addr, 6) == 0)
            return (int)i;
    }
    int idx;
    if (s_count < BLE_SCAN_MAX_RESULTS) {
        idx = (int)s_count++;
    } else {
        /* Table full: recycle the longest-unseen entry so new devices (e.g. a
         * tracker that turns up later) still get recorded. Prefer evicting
         * unclassified devices; only drop a hit if every slot is a hit. */
        idx = -1;
        for (int pass = 0; pass < 2 && idx < 0; pass++) {
            uint32_t oldest_age = 0;
            uint32_t now = now_ms();
            for (size_t i = 0; i < s_count; i++) {
                if (pass == 0 && s_results[i].category != SIG_CAT_NONE)
                    continue;
                uint32_t age = now - s_results[i].last_seen_ms;
                if (idx < 0 || age > oldest_age) {
                    idx = (int)i;
                    oldest_age = age;
                }
            }
        }
    }
    memset(&s_results[idx], 0, sizeof(s_results[idx]));
    s_results[idx].first_seen_ms = now_ms();
    memcpy(s_results[idx].addr, addr, 6);
    return idx;
}

/* Walk BLE advertising data fields looking for a complete or shortened local name. */
static void extract_name(const uint8_t *data, uint8_t len, char *out, size_t out_sz)
{
    size_t i = 0;
    while (i + 1 < len) {
        uint8_t field_len = data[i];
        if (field_len == 0 || i + field_len >= len)
            return;
        uint8_t type = data[i + 1];
        if (type == 0x08 || type == 0x09) { /* shortened / complete local name */
            size_t copy = field_len - 1;
            if (copy >= out_sz)
                copy = out_sz - 1;
            memcpy(out, &data[i + 2], copy);
            out[copy] = 0;
            return;
        }
        i += field_len + 1;
    }
}

/* Called with s_lock held, for an advert that carries Remote ID. */
static void drone_update(const uint8_t addr[6], const uint8_t *data, size_t len, uint32_t now)
{
    int slot = -1, oldest = 0;
    for (int i = 0; i < BLE_SCAN_MAX_DRONES; i++) {
        if (s_drones[i].used && memcmp(s_drones[i].addr, addr, 6) == 0) {
            slot = i;
            break;
        }
        if (!s_drones[i].used) {
            if (slot < 0)
                slot = i;
        } else if (now - s_drones[i].last_ms > now - s_drones[oldest].last_ms || !s_drones[oldest].used) {
            oldest = i;
        }
    }
    if (slot < 0)
        slot = oldest;
    if (!s_drones[slot].used || memcmp(s_drones[slot].addr, addr, 6) != 0) {
        memset(&s_drones[slot], 0, sizeof(s_drones[slot]));
        s_drones[slot].used = true;
        memcpy(s_drones[slot].addr, addr, 6);
    }
    uint8_t before = s_drones[slot].rid.have;
    remoteid_from_ble(data, len, &s_drones[slot].rid);
    s_drones[slot].last_ms = now;
    /* Log which parts have arrived, never the identity or the positions. */
    if (s_drones[slot].rid.have != before)
        ESP_LOGI(TAG, "remote id: now have%s%s%s%s", (s_drones[slot].rid.have & REMOTEID_HAVE_ID) ? " id" : "",
                 (s_drones[slot].rid.have & REMOTEID_HAVE_LOCATION) ? " location" : "",
                 (s_drones[slot].rid.have & REMOTEID_HAVE_SYSTEM) ? " pilot-position" : "",
                 (s_drones[slot].rid.have & REMOTEID_HAVE_OPERATOR) ? " operator-id" : "");
}

/* One advert, legacy or extended, already reduced to what we use. */
typedef struct {
    ble_addr_t addr;
    int8_t rssi;
    uint8_t length_data;
    const uint8_t *data;
    uint8_t flags; /* BLE_ENTRY_* */
} adv_t;

static void handle_adv(const adv_t *d)
{
    uint32_t now = now_ms();
    sig_category_t seen_cat = SIG_CAT_NONE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int idx = find_or_add(d->addr.val);
    if (idx >= 0) {
        s_results[idx].addr_type = d->addr.type;
        s_results[idx].flags = d->flags;
        s_results[idx].rssi = d->rssi;
        s_results[idx].last_seen_ms = now;
        if (s_results[idx].name[0] == 0 && d->length_data > 0) {
            extract_name(d->data, d->length_data, s_results[idx].name, BLE_NAME_LEN);
        }
        /* Classify every advert: a device's adverts change (a tag leaves its
         * owner, a phone alternates advert kinds). classifier_should_relabel()
         * decides when the label follows. */
        if (d->length_data > 0) {
            sig_confidence_t conf;
            sig_match_t match = {0};
            sig_category_t cat = classifier_ble(d->addr.val, d->data, d->length_data, &conf, &match);
            sig_category_t cur = (sig_category_t)s_results[idx].category;
            bool keep_adv = cur == SIG_CAT_NONE; /* unclassified: show the latest advert */
            if (cat != SIG_CAT_NONE && cat == cur) {
                keep_adv = true;
                s_results[idx].match_entry = match.entry;
                s_results[idx].match_alt = match.alt;
                s_results[idx].cat_seen_ms = now;
                if ((uint8_t)conf > s_results[idx].confidence)
                    s_results[idx].confidence = (uint8_t)conf;
            } else if (classifier_should_relabel(cur, cat, now - s_results[idx].cat_seen_ms)) {
                ESP_LOGI(TAG, "%s %s @ RSSI %d  %02X:%02X:%02X:%02X:%02X:%02X%s%s",
                         cur == SIG_CAT_NONE ? "classified" : "relabelled", sig_labels[cat], d->rssi, d->addr.val[5],
                         d->addr.val[4], d->addr.val[3], d->addr.val[2], d->addr.val[1], d->addr.val[0],
                         cur == SIG_CAT_NONE ? "" : "  was ", cur == SIG_CAT_NONE ? "" : sig_labels[cur]);
                s_results[idx].category = (uint16_t)cat;
                s_results[idx].confidence = (uint8_t)conf;
                s_results[idx].cat_seen_ms = now;
                s_results[idx].match_entry = match.entry;
                s_results[idx].match_alt = match.alt;
                keep_adv = true;
            }
            if (keep_adv) {
                uint8_t n = d->length_data > BLE_ADV_MAX ? BLE_ADV_MAX : d->length_data;
                memcpy(s_results[idx].adv, d->data, n);
                s_results[idx].adv_len = n;
                s_results[idx].adv_full = d->length_data;
            }
        }
        seen_cat = (sig_category_t)s_results[idx].category;
    }
    if (remoteid_ble_present(d->data, d->length_data))
        drone_update(d->addr.val, d->data, d->length_data, now);
    xSemaphoreGive(s_lock);

    /* Behavioural detectors: every advert for popup spam, every sighting
     * of a classified device for "following you". */
    behaviour_ble_adv(d->addr.val, d->data, d->length_data, d->rssi, now);
    if (seen_cat != SIG_CAT_NONE)
        behaviour_ble_seen(d->addr.val, seen_cat, d->rssi, now);
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
#ifdef CONFIG_BT_NIMBLE_EXT_ADV
    /* With extended scanning on, every advert arrives this way, legacy ones
     * included. A long advert can come in pieces; each piece is handled on
     * its own, which is enough for signatures that sit in the first fields. */
    if (event->type == BLE_GAP_EVENT_EXT_DISC) {
        const struct ble_gap_ext_disc_desc *e = &event->ext_disc;
        adv_t a = {.addr = e->addr, .rssi = e->rssi, .length_data = e->length_data, .data = e->data};
        if (!(e->props & BLE_HCI_ADV_LEGACY_MASK))
            a.flags |= BLE_ENTRY_EXTENDED;
        if (e->prim_phy == BLE_HCI_LE_PHY_CODED)
            a.flags |= BLE_ENTRY_CODED;
        handle_adv(&a);
        return 0;
    }
#endif
    if (event->type == BLE_GAP_EVENT_DISC) {
        const struct ble_gap_disc_desc *l = &event->disc;
        adv_t a = {.addr = l->addr, .rssi = l->rssi, .length_data = l->length_data, .data = l->data};
        handle_adv(&a);
    }
    return 0;
}

#ifdef FNC_DEMO_DRONE
/* Bench demo, off unless built with -DFNC_DEMO_DRONE: feeds the scanner a
 * made-up drone so the DRONE page can be seen without one. Nothing is
 * transmitted. It flies a slow line near 0 N, 0 E ("Null Island"), with
 * its pilot standing where it took off. Never ship a build with this on. */
static void demo_drone_task(void *arg)
{
    (void)arg;
    static const uint8_t addr[6] = {0x0D, 0xE0, 0x0D, 0xE0, 0x0D, 0xC0};
    uint32_t step = 0;
    for (;;) {
        uint8_t ad[31] = {30, 0x16, 0xFA, 0xFF, 0x0D, (uint8_t)step};
        uint8_t *m = &ad[6];
        int32_t east = (int32_t)(step % 600) * 300; /* drifts about 2 km east, then starts again */
        switch (step % 4) {
        case 0: /* basic id: serial number, multirotor */
            m[0] = 0x02;
            m[1] = 0x12;
            memcpy(&m[2], "DEMO-NOT-REAL-DRONE", 19);
            break;
        case 1: /* location: in the air, heading east, 6 m/s, 40 m up */
        case 3:
            m[0] = 0x12;
            m[1] = 0x20;
            m[2] = 90;
            m[3] = 24;
            m[5] = 0x40; /* latitude 0.0000064 */
            m[9] = (uint8_t)east;
            m[10] = (uint8_t)(east >> 8);
            m[11] = (uint8_t)(east >> 16);
            m[15] = (uint8_t)((1000 + 55) * 2);
            m[16] = (uint8_t)(((1000 + 55) * 2) >> 8);
            m[17] = (uint8_t)((1000 + 40) * 2);
            m[18] = (uint8_t)(((1000 + 40) * 2) >> 8);
            break;
        default: /* system: pilot at the takeoff point */
            m[0] = 0x42;
            m[1] = 0x00;
            m[2] = 0x40;
            m[6] = 1;
            break;
        }
        adv_t a = {.rssi = -60, .length_data = sizeof(ad), .data = ad};
        a.addr.type = 1;
        memcpy(a.addr.val, addr, 6);
        handle_adv(&a);
        step++;
        vTaskDelay(pdMS_TO_TICKS(300));
    }
}
#endif

static void on_sync(void)
{
    ble_hs_id_infer_auto(0, &(uint8_t){0});
    ESP_LOGI(TAG, "nimble sync");
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_scan_init(void)
{
    if (s_initialised)
        return ESP_OK;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock)
        return ESP_ERR_NO_MEM;

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %d", err);
        return err;
    }

    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);

    s_initialised = true;
    ESP_LOGI(TAG, "ble init OK");
    return ESP_OK;
}

esp_err_t ble_scan_start(void)
{
    if (!s_initialised)
        return ESP_ERR_INVALID_STATE;
    if (s_scanning)
        return ESP_OK;

    struct ble_gap_disc_params p = {
        .itvl = 0x50,
        .window = 0x30,
        .filter_policy = BLE_HCI_SCAN_FILT_NO_WL,
        .limited = 0,
        .passive = 1,
        .filter_duplicates = 0,
    };

    uint8_t own = 0;
    ble_hs_id_infer_auto(0, &own);
#ifdef CONFIG_BT_NIMBLE_EXT_ADV
    /* Bluetooth 5: listen on the ordinary 1M PHY and on the long-range
     * coded PHY in turn. The two windows together leave 30% of each
     * interval to Wi-Fi, which shares the radio. */
    struct ble_gap_ext_disc_params uncoded = {.itvl = p.itvl, .window = 0x28, .passive = 1};
    struct ble_gap_ext_disc_params coded = {.itvl = p.itvl, .window = 0x10, .passive = 1};
    int rc = ble_gap_ext_disc(own, 0, 0, 0, BLE_HCI_SCAN_FILT_NO_WL, 0, &uncoded, &coded, gap_event, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "extended scan failed (%d); falling back to legacy", rc);
        rc = ble_gap_disc(own, BLE_HS_FOREVER, &p, gap_event, NULL);
    } else {
        ESP_LOGI(TAG, "scanning: legacy + extended adverts, 1M and coded PHY");
    }
#else
    int rc = ble_gap_disc(own, BLE_HS_FOREVER, &p, gap_event, NULL);
#endif
    if (rc != 0) {
        ESP_LOGE(TAG, "scan start failed: %d", rc);
        return ESP_FAIL;
    }
    s_scanning = true;
#ifdef FNC_DEMO_DRONE
    static bool demo_started;
    if (!demo_started) {
        demo_started = true;
        ESP_LOGW(TAG, "DEMO BUILD: a made-up drone is being fed to the scanner");
        xTaskCreate(demo_drone_task, "demo_drone", 3072, NULL, 3, NULL);
    }
#endif
    return ESP_OK;
}

esp_err_t ble_scan_stop(void)
{
    if (!s_scanning)
        return ESP_OK;
    ble_gap_disc_cancel();
    s_scanning = false;
    return ESP_OK;
}

size_t ble_scan_get_results(ble_scan_entry_t *out, size_t max)
{
    if (!s_lock) /* never started: radios off */
        return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n = s_count < max ? s_count : max;
    memcpy(out, s_results, n * sizeof(ble_scan_entry_t));
    xSemaphoreGive(s_lock);
    return n;
}

bool ble_scan_get_remoteid(const uint8_t addr[6], remoteid_t *out, uint32_t *age_ms)
{
    bool found = false;
    if (!s_lock)
        return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < BLE_SCAN_MAX_DRONES && !found; i++) {
        if (s_drones[i].used && memcmp(s_drones[i].addr, addr, 6) == 0) {
            *out = s_drones[i].rid;
            if (age_ms)
                *age_ms = now_ms() - s_drones[i].last_ms;
            found = true;
        }
    }
    xSemaphoreGive(s_lock);
    return found;
}

void ble_scan_clear(void)
{
    if (!s_lock)
        return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memset(s_drones, 0, sizeof(s_drones));
    s_count = 0;
    memset(s_results, 0, sizeof(s_results));
    xSemaphoreGive(s_lock);
}
