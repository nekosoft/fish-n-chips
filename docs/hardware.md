# Hardware

One ESP-IDF target is one supported board. Everything board-specific that
more than one component needs is in `components/board/board.h`; panel bus
pins live next to their driver in `components/display/`.

## The two boards

| | T-Display v1.1 | T-Display S3 |
|---|---|---|
| Build env | `tdisplay` | `tdisplay_s3` |
| IDF target | `esp32` | `esp32s3` |
| Screen | 1.14″ 240×135 ST7789, SPI | 1.9″ 320×170 ST7789, 8-bit parallel (i80) |
| Touch | none | CST816S on the Touch variant; probed at boot, absent is fine |
| USB | CH9102 serial (`/dev/cu.wchusbserial*`) | native USB Serial/JTAG (`/dev/cu.usbmodem*`) |
| Flash | 4 MB | 16 MB |
| PSRAM | none | 8 MB octal (enabled, not used yet) |
| Wi-Fi | Wi-Fi 4 (802.11 b/g/n), 2.4 GHz only | Wi-Fi 4 (802.11 b/g/n), 2.4 GHz only |
| Bluetooth | 4.2, Classic and LE (fish-n-chips listens to LE only) | 5, LE only |
| BLE 5 extended advertising | chip can't receive it | enabled, with the long-range coded PHY (`CONFIG_BT_NIMBLE_EXT_ADV` in `sdkconfig.defaults.esp32s3`) |
| Run on hardware since the two-board split | **no** | yes |

## Pins

| Function | v1.1 | S3 |
|---|---|---|
| Backlight | GPIO 4 | GPIO 38 |
| Button: BOOT | GPIO 0 (internal pull-up) | GPIO 0 (internal pull-up) |
| Button: user | GPIO 35 (input-only, external pull-up) | GPIO 14 (internal pull-up) |
| Battery sense | GPIO 34, ADC1 ch 6, 2:1 divider enabled by GPIO 14 | GPIO 4, ADC1 ch 3, 2:1 divider, always on |
| Touch SDA / SCL / RST | — | GPIO 18 / 17 / 21 |

The two buttons sit one above the other at the end of the board. Which one
is "top" (up, hold = open) and "bottom" (down, hold = back) follows the
board's orientation, so the roles stay with the button's position.

## Orientation

The device runs rotated 180° from the panel's native landscape
(`BOARD_UPSIDE_DOWN` is 1), applied at boot to the display, the buttons and
the touch map. It is fixed per build, not a setting; override it per env
with `-DBOARD_UPSIDE_DOWN=0`.

## Flash layout

`partitions.csv`, the same on both boards:

| Name | Type | Offset | Size | Holds |
|---|---|---|---|---|
| `nvs` | data | 0x9000 | 24 KB | settings and the ignore list |
| `phy_init` | data | 0xF000 | 4 KB | radio calibration |
| `factory` | app | 0x10000 | 4032 KB | the firmware (about 990 KB on the S3 today) |

There is no OTA partition: firmware is updated over USB.

## Radios

Both chips are Wi-Fi 4 (802.11 b/g/n) on 2.4 GHz only: no 5 GHz or 6 GHz.
Newer Wi-Fi 5, 6 and 7 routers and cameras are still heard when they also
run a 2.4 GHz radio, as most do; ones that use only 5 or 6 GHz are not.

Both chips have one 2.4 GHz radio shared between Wi-Fi and Bluetooth LE;
ESP-IDF's coexistence layer time-slices it. That is why the Wi-Fi scan uses
the IDF default dwell times: shorter custom dwells missed most access points
once Bluetooth was running.
