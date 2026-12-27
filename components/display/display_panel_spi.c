/* T-Display v1.1: 1.14" ST7789V on SPI2. */

#include "display_panel.h"

#include "board.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

#define PIN_MOSI 19
#define PIN_SCLK 18
#define PIN_CS   5
#define PIN_DC   16
#define PIN_RST  23

#define LCD_HOST    SPI2_HOST
#define LCD_PIX_CLK (40 * 1000 * 1000)

/* The ST7789V exposes a 240x320 window; the physical 240x135 panel sits at
 * offset (40, 53) in landscape MADCTL. */
/* Rotated 180 the window moves to the opposite edges:
 * 320 - 240 - 40 = 40 and 240 - 135 - 53 = 52. */
#define X_GAP         40
#define Y_GAP         53
#define Y_GAP_ROTATED 52

static esp_lcd_panel_handle_t s_panel = NULL;

esp_err_t display_panel_init(size_t max_frame_bytes, bool upside_down)
{
    spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = (int)max_frame_bytes + 16,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_DC,
        .cs_gpio_num = PIN_CS,
        .pclk_hz = LCD_PIX_CLK,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io));

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_cfg, &s_panel));

    esp_lcd_panel_reset(s_panel);
    esp_lcd_panel_init(s_panel);
    esp_lcd_panel_invert_color(s_panel, true); /* ST7789 wants inverted */
    esp_lcd_panel_swap_xy(s_panel, true);      /* landscape 240x135 */
    if (upside_down)
        esp_lcd_panel_mirror(s_panel, true, false); /* 180 degrees: flip both axes */
    else
        esp_lcd_panel_mirror(s_panel, false, true);
    esp_lcd_panel_set_gap(s_panel, X_GAP, upside_down ? Y_GAP_ROTATED : Y_GAP);
    esp_lcd_panel_disp_on_off(s_panel, true);
    return ESP_OK;
}

void display_panel_draw(const uint16_t *fb, int w, int h)
{
    if (s_panel)
        esp_lcd_panel_draw_bitmap(s_panel, 0, 0, w, h, fb);
}
