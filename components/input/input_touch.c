#include "input_touch.h"
#include "input.h"

#include <stdbool.h>

#include "board.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"

#if BOARD_HAS_TOUCH

static const char *TAG = "touch";
static bool s_upside_down;
static bool s_present;

bool input_touch_present(void)
{
    return s_present;
}

#define CST816S_ADDR      0x15
#define REG_GESTURE       0x01 /* 0x01..0x06: gesture, touches, X hi/lo, Y hi/lo */
#define REG_DIS_AUTOSLEEP 0xFE

/* Panel-native coords are portrait (170 x 320); we draw landscape 320 x 170
 * with X mirrored (verified on hardware in night-market). Only the
 * left/right split matters here. */
#define RAW_LONG_AXIS 320

#define POLL_MS            20
#define RELEASE_HOLD_POLLS 5            /* ~100 ms of "no finger" before we call it a lift */
#define REARM_US           (150 * 1000) /* ignore re-touches this soon after a lift */
/* A touch must be reported on this many consecutive polls (>= 40 ms) before
 * it counts. On hardware the CST816S produced isolated one-poll phantom
 * touches every few seconds with no finger on the panel, which scrolled the
 * menu and flipped Detector's HITS / SNIFF tab on their own. */
#define PRESS_POLLS    3
#define RAW_SHORT_AXIS 170

static i2c_master_dev_handle_t s_dev;
static QueueHandle_t s_out;

static bool read_touch(int *screen_x, int *screen_y, int *raw_x_out, int *raw_y_out)
{
    uint8_t reg = REG_GESTURE;
    uint8_t buf[6] = {0};
    if (i2c_master_transmit_receive(s_dev, &reg, 1, buf, sizeof(buf), 20) != ESP_OK)
        return false;
    if (buf[1] == 0)
        return false;
    int raw_x = ((buf[2] & 0x0F) << 8) | buf[3];
    int raw_y = ((buf[4] & 0x0F) << 8) | buf[5];
    if (raw_x >= RAW_SHORT_AXIS || raw_y >= RAW_LONG_AXIS)
        return false; /* off-panel coordinates: noise */
    *raw_x_out = raw_x;
    *raw_y_out = raw_y;
    /* Rotated 180 the mirror cancels out. */
    *screen_x = s_upside_down ? raw_y : (RAW_LONG_AXIS - 1) - raw_y;
    *screen_y = s_upside_down ? (RAW_SHORT_AXIS - 1) - raw_x : raw_x;
    return true;
}

static int16_t s_tx, s_ty; /* where the current touch landed */

static void send(btn_id_t id, btn_evt_t evt, uint32_t ms)
{
    input_event_t ev = {.id = id, .evt = evt, .press_ms = ms, .touch = true, .x = s_tx, .y = s_ty};
    xQueueSend(s_out, &ev, 0);
}

static void touch_task(void *arg)
{
    (void)arg;
    bool down = false, long_sent = false;
    btn_id_t id = BTN_DOWN;
    int64_t down_us = 0, rearm_at_us = 0;
    int idle_polls = 0, pending = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        int64_t now = esp_timer_get_time();
        int x = 0, y = 0, rx = 0, ry = 0;
        bool pressed = read_touch(&x, &y, &rx, &ry);

        if (!down) {
            /* Debounce the press: count consecutive touched polls. */
            pending = (pressed && now >= rearm_at_us) ? pending + 1 : 0;
            if (pending >= PRESS_POLLS) {
                pending = 0;
                down = true;
                long_sent = false;
                idle_polls = 0;
                down_us = now - (int64_t)(PRESS_POLLS - 1) * POLL_MS * 1000; /* when the finger landed */
                id = (x < BOARD_DISPLAY_W / 2) ? BTN_DOWN : BTN_UP;
                s_tx = (int16_t)x;
                s_ty = (int16_t)y;
                ESP_LOGD(TAG, "touch raw=(%d,%d) screen=(%d,%d) -> %s", rx, ry, x, y,
                         id == BTN_DOWN ? "left half" : "right half");
                send(id, BTN_EVT_PRESS, 0);
            }
            continue;
        }

        /* Finger is (or was recently) down. The CST816S occasionally drops
         * a sample or re-reports after lift, so require a run of empty
         * polls before releasing. */
        idle_polls = pressed ? 0 : idle_polls + 1;
        if (!long_sent && now - down_us >= LONG_PRESS_US) {
            long_sent = true;
            send(id, BTN_EVT_LONG, (uint32_t)((now - down_us) / 1000));
        }
        if (idle_polls >= RELEASE_HOLD_POLLS) {
            int64_t held = now - down_us - (int64_t)RELEASE_HOLD_POLLS * POLL_MS * 1000;
            send(id, BTN_EVT_RELEASE, (uint32_t)((held > 0 ? held : 0) / 1000));
            down = false;
            rearm_at_us = now + REARM_US;
        }
    }
}

void input_touch_init(QueueHandle_t out_queue, bool upside_down)
{
    s_upside_down = upside_down;
    s_out = out_queue;

    /* Reset pulse; the controller is awake for a while afterwards, so a
     * probe right now is reliable (it NACKs once it auto-sleeps). */
    gpio_config_t rst = {.pin_bit_mask = 1ULL << BOARD_PIN_TOUCH_RST, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&rst);
    gpio_set_level(BOARD_PIN_TOUCH_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(BOARD_PIN_TOUCH_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(60));

    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = -1,
        .scl_io_num = BOARD_PIN_TOUCH_SCL,
        .sda_io_num = BOARD_PIN_TOUCH_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bus_cfg, &bus) != ESP_OK) {
        ESP_LOGW(TAG, "i2c bus init failed; touch disabled");
        return;
    }
    if (i2c_master_probe(bus, CST816S_ADDR, 50) != ESP_OK) {
        ESP_LOGI(TAG, "no CST816S at 0x%02X; buttons only", CST816S_ADDR);
        i2c_del_master_bus(bus);
        return;
    }
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CST816S_ADDR,
        .scl_speed_hz = 400000,
    };
    if (i2c_master_bus_add_device(bus, &dev_cfg, &s_dev) != ESP_OK) {
        ESP_LOGW(TAG, "touch device add failed; touch disabled");
        return;
    }

    /* Keep it awake so polling never hits a sleeping (NACKing) controller. */
    uint8_t cmd[2] = {REG_DIS_AUTOSLEEP, 0x01};
    if (i2c_master_transmit(s_dev, cmd, sizeof(cmd), 20) != ESP_OK)
        ESP_LOGW(TAG, "could not disable auto-sleep; touches may be missed");

    xTaskCreate(touch_task, "touch", 3072, NULL, 9, NULL);
    s_present = true;
    ESP_LOGI(TAG, "CST816S touch OK (left half = LEFT, right half = RIGHT)");
}

#endif /* BOARD_HAS_TOUCH */
