idf_component_register(
    SRCS "input.c" "input_touch.c"
    INCLUDE_DIRS "."
    REQUIRES board driver esp_driver_gpio esp_driver_i2c esp_timer log
)
