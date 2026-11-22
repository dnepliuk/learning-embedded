idf_component_register(
    SRCS "main.c" "display.c" "potentiometer.c" "uart_dma.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_i2c esp_driver_gpio esp_driver_uart esp_lcd esp_adc
)
