#include "input.h"
#include "input_touch.h"

#include "board.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"

static const char *TAG = "input";

/* A button's level is only trusted once no edge has arrived for this long.
 * Every edge restarts the window, so contact chatter (on press and, more
 * often, on release) can't register as extra presses. Was a 10 ms edge
 * filter, which let late release bounce through as a double tap. */
#define SETTLE_US (40 * 1000)

/* Role -> pin. In the original orientation USER is the bottom button;
 * upside down the buttons physically swap ends, so their roles swap too.
 * Set once in input_init(). */
static gpio_num_t s_pins[BTN_COUNT];

static QueueHandle_t s_queue = NULL;
static QueueHandle_t s_isr_queue = NULL;

typedef struct {
    btn_id_t id;
    int64_t ts_us;
} isr_evt_t;

/* The ISR only says "this pin moved"; the level is sampled after settling. */
static IRAM_ATTR void gpio_isr(void *arg)
{
    isr_evt_t e = {
        .id = (btn_id_t)(uintptr_t)arg,
        .ts_us = esp_timer_get_time(),
    };
    xQueueSendFromISR(s_isr_queue, &e, NULL);
}

static void send(btn_id_t id, btn_evt_t evt, uint32_t ms)
{
    input_event_t ev = {.id = id, .evt = evt, .press_ms = ms};
    xQueueSend(s_queue, &ev, 0);
}

static void input_task(void *arg)
{
    (void)arg;
    int64_t press_ts[BTN_COUNT] = {0};
    bool pressed[BTN_COUNT] = {false};
    bool long_sent[BTN_COUNT] = {false};
    int64_t settle_at[BTN_COUNT] = {0}; /* 0 = no pending edge */

    for (;;) {
        bool pending = false;
        for (int i = 0; i < BTN_COUNT; i++)
            pending |= settle_at[i] != 0;

        isr_evt_t e;
        if (xQueueReceive(s_isr_queue, &e, pdMS_TO_TICKS(pending ? 5 : 50)) == pdTRUE)
            settle_at[e.id] = e.ts_us + SETTLE_US;

        int64_t now = esp_timer_get_time();
        for (int i = 0; i < BTN_COUNT; i++) {
            if (settle_at[i] == 0 || now < settle_at[i])
                continue;
            settle_at[i] = 0;

            /* buttons are active-low on every supported board */
            bool now_pressed = gpio_get_level(s_pins[i]) == 0;
            if (now_pressed && !pressed[i]) {
                pressed[i] = true;
                long_sent[i] = false;
                press_ts[i] = now;
                send((btn_id_t)i, BTN_EVT_PRESS, 0);
            } else if (!now_pressed && pressed[i]) {
                pressed[i] = false;
                send((btn_id_t)i, BTN_EVT_RELEASE, (uint32_t)((now - press_ts[i]) / 1000));
            }
        }

        /* long-press polling */
        for (int i = 0; i < BTN_COUNT; i++) {
            if (pressed[i] && !long_sent[i] && (now - press_ts[i] >= LONG_PRESS_US)) {
                long_sent[i] = true;
                send((btn_id_t)i, BTN_EVT_LONG, (uint32_t)((now - press_ts[i]) / 1000));
            }
        }
    }
}

esp_err_t input_init(bool upside_down)
{
    s_pins[BTN_DOWN] = (gpio_num_t)(upside_down ? BOARD_PIN_BTN_BOOT : BOARD_PIN_BTN_USER);
    s_pins[BTN_UP] = (gpio_num_t)(upside_down ? BOARD_PIN_BTN_USER : BOARD_PIN_BTN_BOOT);

    s_queue = xQueueCreate(16, sizeof(input_event_t));
    s_isr_queue = xQueueCreate(32, sizeof(isr_evt_t));
    if (!s_queue || !s_isr_queue)
        return ESP_ERR_NO_MEM;

    /* Pulls follow the physical pin, not the LEFT/RIGHT role. BOOT (GPIO 0)
     * takes the internal pull-up everywhere. The user button depends on the
     * board: GPIO 35 on v1.1 is input-only with an external pull-up
     * (enabling the internal one logs a benign-but-noisy error), GPIO 14 on
     * S3 takes the internal one. */
    gpio_config_t io_boot = {
        .pin_bit_mask = 1ULL << BOARD_PIN_BTN_BOOT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    gpio_config_t io_user = {
        .pin_bit_mask = 1ULL << BOARD_PIN_BTN_USER,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = BOARD_BTN_USER_PULLUP ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&io_boot));
    ESP_ERROR_CHECK(gpio_config(&io_user));

    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(s_pins[BTN_DOWN], gpio_isr, (void *)(uintptr_t)BTN_DOWN));
    ESP_ERROR_CHECK(gpio_isr_handler_add(s_pins[BTN_UP], gpio_isr, (void *)(uintptr_t)BTN_UP));

    xTaskCreate(input_task, "input", 2048, NULL, 10, NULL);
#if BOARD_HAS_TOUCH
    input_touch_init(s_queue, upside_down); /* absent touch controller is not an error */
#endif
    ESP_LOGI(TAG, "input init OK");
    return ESP_OK;
}

QueueHandle_t input_queue(void)
{
    return s_queue;
}

bool input_has_touch(void)
{
#if BOARD_HAS_TOUCH
    return input_touch_present();
#else
    return false;
#endif
}
