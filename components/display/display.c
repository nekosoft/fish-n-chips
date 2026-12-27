#include "display.h"
#include "font6x8.h"

#include <string.h>

#include "display_panel.h"

#include "driver/ledc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "display";

static uint16_t *s_fb = NULL; /* framebuffer, DISPLAY_W * DISPLAY_H uint16_t, big-endian RGB565 */

static void backlight_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&t);

    ledc_channel_config_t c = {
        .gpio_num = BOARD_PIN_LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 200,
        .hpoint = 0,
    };
    ledc_channel_config(&c);
}

void display_backlight(uint8_t percent)
{
    if (percent > 100)
        percent = 100;
    uint32_t duty = (percent * 255) / 100;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

esp_err_t display_init(bool upside_down)
{
    s_fb = heap_caps_malloc(DISPLAY_W * DISPLAY_H * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (!s_fb) {
        ESP_LOGE(TAG, "framebuffer alloc failed");
        return ESP_ERR_NO_MEM;
    }
    memset(s_fb, 0, DISPLAY_W * DISPLAY_H * sizeof(uint16_t));

    esp_err_t err = display_panel_init(DISPLAY_W * DISPLAY_H * sizeof(uint16_t), upside_down);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel init failed: %s", esp_err_to_name(err));
        return err;
    }

    backlight_init();
    display_backlight(80);

    ESP_LOGI(TAG, "display init OK (%s, %dx%d)", BOARD_NAME, DISPLAY_W, DISPLAY_H);
    return ESP_OK;
}

static inline bool in_bounds(int x, int y)
{
    return (unsigned)x < DISPLAY_W && (unsigned)y < DISPLAY_H;
}

void display_pixel(int x, int y, uint16_t color)
{
    if (!in_bounds(x, y))
        return;
    s_fb[y * DISPLAY_W + x] = __builtin_bswap16(color); /* panel expects big-endian */
}

void display_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > DISPLAY_W)
        w = DISPLAY_W - x;
    if (y + h > DISPLAY_H)
        h = DISPLAY_H - y;
    if (w <= 0 || h <= 0)
        return;

    uint16_t be = __builtin_bswap16(color);
    for (int row = y; row < y + h; row++) {
        uint16_t *p = &s_fb[row * DISPLAY_W + x];
        for (int col = 0; col < w; col++)
            p[col] = be;
    }
}

void display_hline(int x, int y, int w, uint16_t color)
{
    display_fill_rect(x, y, w, 1, color);
}

void display_vline(int x, int y, int h, uint16_t color)
{
    display_fill_rect(x, y, 1, h, color);
}

void display_clear(uint16_t color)
{
    display_fill_rect(0, 0, DISPLAY_W, DISPLAY_H, color);
}

void display_blit_char(int x, int y, char c, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (scale == 0)
        scale = 1;
    unsigned idx;
    if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7F) {
        idx = 0; /* blank */
    } else {
        idx = (unsigned char)c - 0x20;
    }
    const uint8_t *glyph = font5x7[idx];

    for (int col = 0; col < FONT_W; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < FONT_H; row++) {
            uint16_t color = (bits & (1 << row)) ? fg : bg;
            display_fill_rect(x + col * scale, y + row * scale, scale, scale, color);
        }
    }
    /* 1-column inter-char gap filled with bg */
    display_fill_rect(x + FONT_W * scale, y, scale, FONT_H * scale, bg);
    /* 1-row descender gap */
    display_fill_rect(x, y + FONT_H * scale, FONT_CELL_W * scale, scale, bg);
}

int display_blit_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (scale == 0)
        scale = 1;
    int cx = x;
    while (*s) {
        display_blit_char(cx, y, *s++, fg, bg, scale);
        cx += FONT_CELL_W * scale;
    }
    return cx - x;
}

void display_flush(void)
{
    if (!s_fb)
        return;
    display_panel_draw(s_fb, DISPLAY_W, DISPLAY_H);
}

void display_blit_sprite(const sprite_t *s, int x, int y, uint8_t scale)
{
    display_blit_sprite_flip(s, x, y, scale, false);
}

void display_blit_sprite_flip(const sprite_t *s, int x, int y, uint8_t scale, bool hflip)
{
    if (!s)
        return;
    if (scale == 0)
        scale = 1;
    for (uint16_t row = 0; row < s->height; row++) {
        const char *r = s->rows[row];
        for (uint16_t col = 0; col < s->width; col++) {
            char c = r[col];
            if (c == '\0')
                break;
            if (c == '.' || c == ' ')
                continue;
            const char *p = strchr(s->key, c);
            if (!p)
                continue;
            uint16_t color = s->palette[p - s->key];
            int dcol = hflip ? s->width - 1 - col : col;
            display_fill_rect(x + dcol * scale, y + row * scale, scale, scale, color);
        }
    }
}

void display_blit_anim(const anim_t *a, int x, int y, uint8_t scale, uint32_t t_ms)
{
    if (!a || a->count == 0 || !a->frames)
        return;
    uint32_t fm = a->frame_ms ? a->frame_ms : 100;
    uint32_t total = (uint32_t)a->count * fm;
    uint32_t t = a->loop ? (t_ms % total) : (t_ms >= total ? total - 1 : t_ms);
    uint32_t idx = t / fm;
    if (idx >= a->count)
        idx = a->count - 1;
    display_blit_sprite(&a->frames[idx], x, y, scale);
}
