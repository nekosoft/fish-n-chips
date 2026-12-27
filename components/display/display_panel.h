#pragma once

/* Private to the display component: the per-board panel bus backend.
 * display.c owns the framebuffer and drawing; a backend only brings the
 * panel up and pushes whole frames. Exactly one backend is compiled in,
 * chosen by IDF target in CMakeLists.txt. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/* max_frame_bytes: size of one full frame, for sizing DMA transfers.
 * upside_down: rotate 180 degrees from the original landscape layout. */
esp_err_t display_panel_init(size_t max_frame_bytes, bool upside_down);

/* Push a full w x h frame of big-endian RGB565. */
void display_panel_draw(const uint16_t *fb, int w, int h);
