#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "potentiometer.h"

/* Single caller (app_main). UART0 -> onboard CH343, 115200 8N1. */
esp_err_t uart_dma_init(void);
esp_err_t uart_dma_send_window(const potentiometer_reading_t *reading, uint32_t sequence);
esp_err_t uart_dma_send_status(const char *message, esp_err_t status);
