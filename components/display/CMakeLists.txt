# One panel backend per board; IDF_TARGET picks it (see components/board).
if(IDF_TARGET STREQUAL "esp32s3")
    set(panel_src "display_panel_i80.c")
else()
    set(panel_src "display_panel_spi.c")
endif()

idf_component_register(
    SRCS "display.c" "${panel_src}"
    INCLUDE_DIRS "."
    REQUIRES board driver esp_driver_ledc esp_driver_gpio esp_driver_spi esp_lcd esp_common log
)
