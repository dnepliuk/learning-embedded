#pragma once

#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "potentiometer.h"

/* SSD1306 128x64, with the orientation used in modules 4.3/4.4. */
esp_err_t display_init(i2c_master_bus_handle_t bus, uint8_t address);
esp_err_t display_show_potentiometer(const potentiometer_reading_t *reading);
esp_err_t display_show_message(const char *title, const char *detail);
