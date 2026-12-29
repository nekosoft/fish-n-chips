#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#include "board.h"

#define DISPLAY_W BOARD_DISPLAY_W
#define DISPLAY_H BOARD_DISPLAY_H

/* Public font cell dimensions (full glyph size including inter-char/line gap).
 * Internal glyph bitmap is 5x7; cell is 6x8 after padding. */
#define FONT_CELL_W 6
#define FONT_CELL_H 8

/* RGB565 helpers */
#define RGB565(r, g, b) ((uint16_t)(((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

#define COLOR_BLACK   0x0000
#define COLOR_WHITE   0xFFFF
#define COLOR_RED     0xF800
#define COLOR_GREEN   0x07E0
#define COLOR_BLUE    0x001F
#define COLOR_YELLOW  0xFFE0
#define COLOR_CYAN    0x07FF
#define COLOR_MAGENTA 0xF81F
#define COLOR_GRAY    0x7BEF
#define COLOR_DKGRAY  0x39E7

/* Pastel palette for the Cute mode. */
#define COLOR_HOT_PINK   0xFBB6 /* ~ ff69b4 */
#define COLOR_PINK       0xFDB8 /* ~ ffb6c1 */
#define COLOR_LT_PINK    0xFEDC /* ~ ffddee */
#define COLOR_PURPLE     0x8010 /* ~ 800080 */
#define COLOR_LAVENDER   0xDEDB /* ~ dcd0ff */
#define COLOR_MINT       0xBF7E /* ~ b2ffcc */
#define COLOR_NAVY       0x1867 /* deep purple-indigo "ocean" */
#define COLOR_MED_PURPLE 0x82D5 /* ~ 8259ab; medium purple that reads white text well */
#define COLOR_SKY        0x5DBF /* ~ 5ab4ff; light blue that reads on black */

/* upside_down: rotate 180 degrees (USB on the other side). */
esp_err_t display_init(bool upside_down);

/* Backlight power 0..100 */
void display_backlight(uint8_t percent);

/* Primitives operate on an internal framebuffer; call display_flush() to send. */
void display_clear(uint16_t color);
void display_fill_rect(int x, int y, int w, int h, uint16_t color);
void display_hline(int x, int y, int w, uint16_t color);
void display_vline(int x, int y, int h, uint16_t color);
void display_pixel(int x, int y, uint16_t color);

/* Draws a single glyph at pixel (x, y). Characters outside 0x20..0x7F render as blanks. */
void display_blit_char(int x, int y, char c, uint16_t fg, uint16_t bg, uint8_t scale);

/* Draws a null-terminated string. Returns the x advance (in pixels). */
int display_blit_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale);

/* Push the framebuffer (or dirty regions) to the panel. */
void display_flush(void);

/* -----------------------------------------------------------------
 * Mini pixel-art engine
 *
 * A sprite is "pixel art stored as text". Each row of the sprite is a
 * C string, one character per pixel. '.' or ' ' means transparent;
 * any other character is looked up in `key` to find its colour in
 * `palette`. The sprite blits at an integer scale (each character
 * becomes an N x N block of pixels on screen).
 *
 * To edit a sprite, open its definition file and change characters
 * in the rows. All rows must stay the same length as `width`, and
 * the number of rows must match `height`.
 * ---------------------------------------------------------------- */

typedef struct {
    uint16_t width;
    uint16_t height;
    const char *key;         /* non-'.' chars; one entry per palette index */
    const uint16_t *palette; /* same length as strlen(key) */
    const char *const *rows; /* `height` strings of length `width` */
} sprite_t;

void display_blit_sprite(const sprite_t *s, int x, int y, uint8_t scale);

/* As display_blit_sprite, optionally mirrored left-to-right (a character
 * drawn facing right can face left). */
void display_blit_sprite_flip(const sprite_t *s, int x, int y, uint8_t scale, bool hflip);

/* Animated sprite: an ordered list of same-dimensioned frames played back
 * at `frame_ms` per frame. Pass elapsed time (any monotonic ms source)
 * to display_blit_anim and it picks the right frame. */
typedef struct {
    const sprite_t *frames;
    uint16_t count;
    uint16_t frame_ms;
    bool loop;
} anim_t;

void display_blit_anim(const anim_t *a, int x, int y, uint8_t scale, uint32_t t_ms);
