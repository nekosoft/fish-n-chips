#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

typedef enum {
    /* The two buttons sit one above the other at the end of the board. */
    BTN_DOWN = 0, /* the bottom one (either orientation): down, hold = back; also left half of touch */
    BTN_UP = 1,   /* the top one: up, hold = open / select; also right half of touch */
    BTN_COUNT
} btn_id_t;

typedef enum {
    BTN_EVT_PRESS = 0,
    BTN_EVT_RELEASE,
    BTN_EVT_LONG,
} btn_evt_t;

typedef struct {
    btn_id_t id;
    btn_evt_t evt;
    uint32_t press_ms; /* duration for RELEASE; 0 otherwise */
    bool touch;        /* came from the touch panel (S3) rather than a button */
    int16_t x, y;      /* touch: screen position where the finger landed */
} input_event_t;

/* Hold time after which a LONG event fires (buttons and touch alike). */
#define LONG_PRESS_US (600 * 1000)

/* upside_down: swap which physical button is UP/DOWN and flip the touch map. */
esp_err_t input_init(bool upside_down);

/* Is there a working touch panel? False on the v1.1 and on the non-touch
 * T-Display S3, which is probed at boot. The UI uses it to show button
 * hints instead of tap targets. */
bool input_has_touch(void);

/* Returns a queue of input_event_t. Non-blocking consumers can xQueueReceive with 0 timeout. */
QueueHandle_t input_queue(void);
