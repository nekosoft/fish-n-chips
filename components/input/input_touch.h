#pragma once

/* Private to the input component: CST816S touch backend (T-Display S3
 * Touch variant). Converts taps into the same input_event_t stream the
 * buttons produce: a touch that starts on the left half of the screen is
 * BTN_DOWN, right half is BTN_UP, with PRESS / LONG / RELEASE timing
 * identical to a physical button. The UI stays button-first. */

#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/* Probes the controller and starts a polling task. If no controller
 * answers (non-touch board variant), logs once and returns quietly. */
void input_touch_init(QueueHandle_t out_queue, bool upside_down);

/* True once a controller answered and its task is running. */
bool input_touch_present(void);
