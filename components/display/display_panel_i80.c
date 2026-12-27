/* T-Display S3: 1.9" ST7789 (170x320 native, drawn landscape 320x170) on an
 * 8-bit i80 parallel bus. Ported from the night-market prototype. */

#include "display_panel.h"

#include "board.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

#define PIN_PWR_EN 15 /* LCD + backlight power; must be HIGH on battery */
#define PIN_RD     9  /* unused read strobe, held HIGH */
#define PIN_WR     8
#define PIN_DC     7
#define PIN_CS     6
#define PIN_RST    5

#define PIN_D0 39
#define PIN_D1 40
#define PIN_D2 41
#define PIN_D3 42
#define PIN_D4 45
#define PIN_D5 46
#define PIN_D6 47
#define PIN_D7 48

#define LCD_PIX_CLK (20 * 1000 * 1000)

/* In landscape the 170-row visible window sits at offset (0, 35) of the
 * ST7789's 240x320 memory. */
/* 240 - 170 - 35 = 35, so the same offset holds when rotated 180. */
#define X_GAP 0
#define Y_GAP 35

static esp_lcd_panel_handle_t s_panel = NULL;

static void drive_high(int pin)
{
    gpio_config_t io = {.pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&io);
    gpio_set_level(pin, 1);
}

esp_err_t display_panel_init(size_t max_frame_bytes, bool upside_down)
{
    drive_high(PIN_PWR_EN);
    drive_high(PIN_RD);

    esp_lcd_i80_bus_handle_t bus = NULL;
    esp_lcd_i80_bus_config_t bus_cfg = {
        .dc_gpio_num = PIN_DC,
        .wr_gpio_num = PIN_WR,
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .data_gpio_nums = {PIN_D0, PIN_D1, PIN_D2, PIN_D3, PIN_D4, PIN_D5, PIN_D6, PIN_D7},
        .bus_width = 8,
        .max_transfer_bytes = max_frame_bytes + 16,
        .psram_trans_align = 64,
        .sram_trans_align = 4,
    };
    ESP_ERROR_CHECK(esp_lcd_new_i80_bus(&bus_cfg, &bus));

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_i80_config_t io_cfg = {
        .cs_gpio_num = PIN_CS,
        .pclk_hz = LCD_PIX_CLK,
        .trans_queue_depth = 10,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .dc_levels =
            {
                .dc_idle_level = 0,
                .dc_cmd_level = 0,
                .dc_dummy_level = 0,
                .dc_data_level = 1,
            },
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i80(bus, &io_cfg, &io));

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_cfg, &s_panel));

    esp_lcd_panel_reset(s_panel);
    esp_lcd_panel_init(s_panel);
    esp_lcd_panel_invert_color(s_panel, true);
    esp_lcd_panel_swap_xy(s_panel, true);
    if (upside_down)
        esp_lcd_panel_mirror(s_panel, true, false); /* 180 degrees: flip both axes */
    else
        esp_lcd_panel_mirror(s_panel, false, true);
    esp_lcd_panel_set_gap(s_panel, X_GAP, Y_GAP);
    esp_lcd_panel_disp_on_off(s_panel, true);
    return ESP_OK;
}

void display_panel_draw(const uint16_t *fb, int w, int h)
{
    if (s_panel)
        esp_lcd_panel_draw_bitmap(s_panel, 0, 0, w, h, fb);
}
