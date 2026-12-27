#pragma once

/*
 * Board selection. One IDF target == one supported board:
 *
 *   esp32   -> LilyGo T-Display v1.1  (1.14" 240x135 ST7789 over SPI)
 *   esp32s3 -> LilyGo T-Display S3    (1.9"  320x170 ST7789 over 8-bit i80,
 *                                      optional CST816S touch)
 *
 * Only pins that more than one component cares about live here. Panel bus
 * pins live next to their driver (components/display/display_panel_*.c).
 */

#include "sdkconfig.h"

/* Orientation, fixed per build (it used to be a setting). 1 = rotated 180
 * degrees from the original landscape layout (USB on the other side), how
 * the device is held. display_init() / input_init() take it as a parameter.
 * Override per env with -DBOARD_UPSIDE_DOWN=0. */
#ifndef BOARD_UPSIDE_DOWN
#define BOARD_UPSIDE_DOWN 1
#endif

#if CONFIG_IDF_TARGET_ESP32S3

#define BOARD_NAME        "T-Display S3"
#define BOARD_TDISPLAY_S3 1

#define BOARD_DISPLAY_W  320
#define BOARD_DISPLAY_H  170
#define BOARD_PIN_LCD_BL 38

/* BOOT and KEY buttons, active-low. Both pads support internal pull-ups. */
#define BOARD_PIN_BTN_BOOT    0
#define BOARD_PIN_BTN_USER    14
#define BOARD_BTN_USER_PULLUP 1

/* Battery: GPIO 4 -> ADC1_CH3 through a 2:1 divider, always enabled. */
#define BOARD_BAT_ADC_CHAN 3
#define BOARD_PIN_BAT_EN   (-1)

/* Held high to keep the screen and the board powered when running from
 * the battery alone (LilyGo's PIN_POWER_ON). */
#define BOARD_PIN_POWER_ON 15

/* CST816S touch on the "Touch" variant; probed at boot, absent is fine. */
#define BOARD_HAS_TOUCH     1
#define BOARD_PIN_TOUCH_SDA 18
#define BOARD_PIN_TOUCH_SCL 17
#define BOARD_PIN_TOUCH_RST 21

#elif CONFIG_IDF_TARGET_ESP32

#define BOARD_NAME     "T-Display v1.1"
#define BOARD_TDISPLAY 1

#define BOARD_DISPLAY_W       240
#define BOARD_DISPLAY_H       135
#define BOARD_PIN_LCD_BL      4

/* GPIO 0 (BOOT) has an internal pull-up. GPIO 35 is input-only with no
 * internal pull; the board fits an external one. */
#define BOARD_PIN_BTN_BOOT    0
#define BOARD_PIN_BTN_USER    35
#define BOARD_BTN_USER_PULLUP 0

/* Battery: GPIO 34 -> ADC1_CH6 through a 2:1 divider enabled by GPIO 14. */
#define BOARD_BAT_ADC_CHAN    6
#define BOARD_PIN_BAT_EN      14
#define BOARD_PIN_POWER_ON    (-1)

#define BOARD_HAS_TOUCH 0

#else
#error "Unsupported IDF target: add a board section to components/board/board.h"
#endif
