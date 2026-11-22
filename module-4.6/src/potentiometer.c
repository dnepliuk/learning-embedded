#include "potentiometer.h"

#include <stdbool.h>
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_continuous.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "soc/soc_caps.h"

#define FRAME_SAMPLES 64
#define FRAME_BYTES (FRAME_SAMPLES * SOC_ADC_DIGI_RESULT_BYTES)
#define ADC_ATTENUATION ADC_ATTEN_DB_12

static const char *TAG = "pot_adc";
static adc_continuous_handle_t s_adc;
static adc_cali_handle_t s_calibration;
static adc_channel_t s_channel;
static bool s_running;
static bool s_overflow;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

/* ISR: only record a lost-data condition; never draw or print here. */
static bool IRAM_ATTR on_pool_overflow(adc_continuous_handle_t handle,
                                     const adc_continuous_evt_data_t *event, void *context)
{
    (void)handle;
    (void)event;
    (void)context;
    portENTER_CRITICAL_ISR(&s_lock);
    s_overflow = true;
    portEXIT_CRITICAL_ISR(&s_lock);
    return false;
}

static bool pool_overflowed(void)
{
    portENTER_CRITICAL(&s_lock);
    const bool overflow = s_overflow;
    portEXIT_CRITICAL(&s_lock);
    return overflow;
}

void potentiometer_deinit(void)
{
    if (s_running) {
        const esp_err_t err = adc_continuous_stop(s_adc);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "ADC stop failed: %s", esp_err_to_name(err));
            return;
        }
        s_running = false;
    }
    if (s_adc) {
        const esp_err_t err = adc_continuous_deinit(s_adc);
        if (err != ESP_OK) { ESP_LOGE(TAG, "ADC deinit failed: %s", esp_err_to_name(err)); return; }
        s_adc = NULL;
    }
    if (s_calibration) {
        const esp_err_t err = adc_cali_delete_scheme_curve_fitting(s_calibration);
        if (err != ESP_OK) { ESP_LOGE(TAG, "Calibration deinit failed: %s", esp_err_to_name(err)); return; }
        s_calibration = NULL;
    }
}

esp_err_t potentiometer_init(void)
{
    if (s_adc || s_calibration) return ESP_ERR_INVALID_STATE;
    adc_unit_t unit;
    ESP_RETURN_ON_ERROR(adc_continuous_io_to_channel(POT_GPIO, &unit, &s_channel),
                        TAG, "GPIO is not an ADC input");
    ESP_RETURN_ON_FALSE(unit == ADC_UNIT_1, ESP_ERR_NOT_SUPPORTED, TAG,
                        "ESP32-S3 DMA sampling requires ADC1");

    const adc_cali_curve_fitting_config_t calibration_config = {
        .unit_id = unit,
        .chan = s_channel,
        .atten = ADC_ATTENUATION,
        .bitwidth = ADC_BITWIDTH_12,
    };
    ESP_RETURN_ON_ERROR(adc_cali_create_scheme_curve_fitting(&calibration_config, &s_calibration),
                        TAG, "ADC calibration unavailable; voltage cannot be reported");

    const adc_continuous_handle_cfg_t buffer_config = {
        .max_store_buf_size = 4096,
        .conv_frame_size = FRAME_BYTES,
    };
    esp_err_t err = adc_continuous_new_handle(&buffer_config, &s_adc);
    if (err != ESP_OK) goto failed;

    adc_digi_pattern_config_t pattern = {
        .atten = ADC_ATTENUATION,
        .channel = s_channel,
        .unit = unit,
        .bit_width = ADC_BITWIDTH_12,
    };
    const adc_continuous_config_t config = {
        .sample_freq_hz = POT_SAMPLE_FREQ_HZ,
        .conv_mode = ADC_CONV_SINGLE_UNIT_1,
        .pattern_num = 1,
        .adc_pattern = &pattern,
    };
    err = adc_continuous_config(s_adc, &config);
    if (err != ESP_OK) goto failed;

    const adc_continuous_evt_cbs_t callbacks = {.on_pool_ovf = on_pool_overflow};
    err = adc_continuous_register_event_callbacks(s_adc, &callbacks, NULL);
    if (err != ESP_OK) goto failed;
    portENTER_CRITICAL(&s_lock);
    s_overflow = false;
    portEXIT_CRITICAL(&s_lock);

    err = adc_continuous_start(s_adc);
    if (err != ESP_OK) goto failed;
    s_running = true;
    ESP_LOGI(TAG, "GPIO%d ADC1_CH%d: DMA, %d samples/s, 12-bit, calibrated",
             POT_GPIO, (int)s_channel, POT_SAMPLE_FREQ_HZ);
    return ESP_OK;

failed:
    potentiometer_deinit();
    return err;
}

esp_err_t potentiometer_read(potentiometer_reading_t *reading)
{
    if (!reading) return ESP_ERR_INVALID_ARG;
    if (!s_running) return ESP_ERR_INVALID_STATE;
    *reading = (potentiometer_reading_t){0};

    /* Aligned application buffer. The driver owns the actual DMA buffers. */
    uint32_t frame_words[FRAME_BYTES / sizeof(uint32_t)];
    adc_continuous_data_t samples[FRAME_SAMPLES];
    uint32_t count = 0;
    uint32_t raw_sum = 0;
    int64_t voltage_sum = 0;

    while (count < POT_WINDOW_SAMPLES) {
        if (pool_overflowed()) {
            ESP_LOGE(TAG, "ADC DMA pool overflow; incomplete window discarded");
            return ESP_ERR_INVALID_STATE;
        }
        const uint32_t remaining = POT_WINDOW_SAMPLES - count;
        const uint32_t requested = remaining < FRAME_SAMPLES ? remaining : FRAME_SAMPLES;
        uint32_t bytes_read = 0;
        /* Blocks the task while ADC and DMA collect the next frame. */
        ESP_RETURN_ON_ERROR(adc_continuous_read(s_adc, (uint8_t *)frame_words,
                            requested * SOC_ADC_DIGI_RESULT_BYTES, &bytes_read, 1000),
                            TAG, "ADC DMA read failed");
        uint32_t parsed = 0;
        ESP_RETURN_ON_ERROR(adc_continuous_parse_data(s_adc, (uint8_t *)frame_words,
                            bytes_read, samples, &parsed), TAG, "ADC frame parsing failed");
        for (uint32_t i = 0; i < parsed; ++i) {
            ESP_RETURN_ON_FALSE(samples[i].valid && samples[i].unit == ADC_UNIT_1 &&
                                samples[i].channel == s_channel && samples[i].raw_data <= 4095,
                                ESP_ERR_INVALID_RESPONSE, TAG, "Unexpected ADC sample");
            int voltage_mv;
            ESP_RETURN_ON_ERROR(adc_cali_raw_to_voltage(s_calibration, samples[i].raw_data,
                                &voltage_mv), TAG, "ADC calibration failed");
            raw_sum += samples[i].raw_data;
            voltage_sum += voltage_mv;
            reading->raw_samples[count] = (uint16_t)samples[i].raw_data;
            if (count == 0 || voltage_mv < reading->min_mv) reading->min_mv = voltage_mv;
            if (count == 0 || voltage_mv > reading->max_mv) reading->max_mv = voltage_mv;
            ++count;
        }
    }
    if (pool_overflowed()) {
        ESP_LOGE(TAG, "ADC DMA pool overflow; incomplete window discarded");
        return ESP_ERR_INVALID_STATE;
    }
    reading->raw_average = (raw_sum + count / 2) / count;
    const int64_t rounding = voltage_sum >= 0 ? (int64_t)count / 2 : -(int64_t)count / 2;
    reading->voltage_mv = (int)((voltage_sum + rounding) / count);
    reading->samples = count;
    reading->pp_mv = reading->max_mv - reading->min_mv;
    return ESP_OK;
}
