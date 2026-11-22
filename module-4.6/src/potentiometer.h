#pragma once

#include <stdint.h>
#include "esp_err.h"

#define POT_GPIO 1
#define POT_SAMPLE_FREQ_HZ 1000
#define POT_WINDOW_SAMPLES 256

typedef struct {
    uint32_t raw_average;  /* Mean 12-bit ADC code, 0..4095. */
    int voltage_mv;       /* Mean of individually calibrated samples. */
    int min_mv;
    int max_mv;
    int pp_mv;
    uint32_t samples;
    uint16_t raw_samples[POT_WINDOW_SAMPLES]; /* Every sample, in acquisition order. */
} potentiometer_reading_t;

esp_err_t potentiometer_init(void);
/* Wait for a window of samples collected by the continuous ADC DMA driver. */
esp_err_t potentiometer_read(potentiometer_reading_t *reading);
void potentiometer_deinit(void);
