#include "uart_dma.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "driver/uart.h"
#include "driver/uhci.h"
#include "esp_heap_caps.h"

#define TX_BUFFER_BYTES 2048u
#define DMA_ALIGNMENT 32u
#define RAW_PER_LINE 64u
#define TX_TIMEOUT_MS 1000

_Static_assert(TX_BUFFER_BYTES >= POT_WINDOW_SAMPLES * 5u + 512u,
               "TX buffer must fit every raw sample, headers, statistics and padding");

static uhci_controller_handle_t s_uhci;
static char *s_tx;
static bool s_faulted;

/* Reserve alignment space; detect truncation before submitting anything to DMA. */
static esp_err_t append(size_t *used, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
static esp_err_t append(size_t *used, const char *format, ...)
{
    const size_t available = TX_BUFFER_BYTES - DMA_ALIGNMENT - *used;
    va_list args;
    va_start(args, format);
    const int written = vsnprintf(s_tx + *used, available, format, args);
    va_end(args);
    if (written < 0 || (size_t)written >= available) return ESP_ERR_INVALID_SIZE;
    *used += (size_t)written;
    return ESP_OK;
}

static esp_err_t transmit(size_t used)
{
    if (used < 2 || s_tx[used - 2] != '\r' || s_tx[used - 1] != '\n') return ESP_ERR_INVALID_ARG;
    const size_t padded = (used + DMA_ALIGNMENT - 1u) & ~(DMA_ALIGNMENT - 1u);
    if (padded > TX_BUFFER_BYTES) return ESP_ERR_INVALID_SIZE;
    /* UHCI requires aligned address AND length. Pad the final line with spaces
     * before CRLF, so each subsequent packet still starts on a new line. */
    memset(s_tx + used - 2, ' ', padded - used);
    s_tx[padded - 2] = '\r';
    s_tx[padded - 1] = '\n';

    esp_err_t err = uhci_transmit(s_uhci, (uint8_t *)s_tx, padded);
    if (err != ESP_OK) return err;
    /* This blocks only the task; the transfer itself is performed by DMA.
     * The ADC DMA continues independently during this wait. */
    err = uhci_wait_all_tx_transaction_done(s_uhci, TX_TIMEOUT_MS);
    if (err != ESP_OK) {
        /* A timeout does NOT cancel DMA. Keep the buffer alive and unchanged,
         * reject all future writes, and let main stop acquisition. */
        s_faulted = true;
    }
    return err;
}

esp_err_t uart_dma_init(void)
{
    if (s_uhci || s_tx) return ESP_ERR_INVALID_STATE;
    /* Main disables normal logs before handing UART0 to UHCI. */
    esp_err_t err = uart_wait_tx_idle_polling(UART_NUM_0);
    if (err != ESP_OK) return err;
    const uart_config_t uart_config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    err = uart_param_config(UART_NUM_0, &uart_config);
    if (err != ESP_OK) return err;
    err = uart_set_pin(UART_NUM_0, 43, 44, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) return err;

    s_tx = heap_caps_aligned_alloc(DMA_ALIGNMENT, TX_BUFFER_BYTES,
                                  MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_tx) return ESP_ERR_NO_MEM;
    const uhci_controller_config_t config = {
        .uart_port = UART_NUM_0,
        .tx_trans_queue_depth = 1,
        .max_transmit_size = TX_BUFFER_BYTES,
        .max_transmit_buffer_count = 1,
        /* The driver allocates RX descriptors too; RX is never started. */
        .max_receive_internal_mem = 256,
        .dma_burst_size = DMA_ALIGNMENT,
        .rx_eof_flags.idle_eof = 1,
    };
    err = uhci_new_controller(&config, &s_uhci);
    if (err != ESP_OK) {
        free(s_tx);
        s_tx = NULL;
        return err;
    }
    s_faulted = false;
    return ESP_OK;
}

esp_err_t uart_dma_send_status(const char *message, esp_err_t status)
{
    if (!s_uhci || !s_tx || s_faulted) return ESP_ERR_INVALID_STATE;
    if (!message) return ESP_ERR_INVALID_ARG;
    size_t used = 0;
    esp_err_t err = append(&used, "DMA %s: %s\r\n", message, esp_err_to_name(status));
    return err == ESP_OK ? transmit(used) : err;
}

esp_err_t uart_dma_send_window(const potentiometer_reading_t *reading, uint32_t sequence)
{
    if (!s_uhci || !s_tx || s_faulted) return ESP_ERR_INVALID_STATE;
    if (!reading || reading->samples != POT_WINDOW_SAMPLES) return ESP_ERR_INVALID_ARG;
    size_t used = 0;
    esp_err_t err;
    for (uint32_t start = 0; start < reading->samples; start += RAW_PER_LINE) {
        err = append(&used, "RAW #%" PRIu32 " [%" PRIu32 "]:", sequence, start);
        if (err != ESP_OK) return err;
        const uint32_t end = start + RAW_PER_LINE < reading->samples ?
                             start + RAW_PER_LINE : reading->samples;
        for (uint32_t i = start; i < end; ++i) {
            if (reading->raw_samples[i] > 4095) return ESP_ERR_INVALID_ARG;
            err = append(&used, "%s%u", i == start ? "" : ",", (unsigned)reading->raw_samples[i]);
            if (err != ESP_OK) return err;
        }
        err = append(&used, "\r\n");
        if (err != ESP_OK) return err;
    }
    err = append(&used, "STAT #%" PRIu32 " N=%" PRIu32 " RAWavg=%" PRIu32
                 " Vmin=%.3f Vmax=%.3f Vpp=%.3f Vavg=%.3f V\r\n",
                 sequence, reading->samples, reading->raw_average,
                 reading->min_mv / 1000.0, reading->max_mv / 1000.0,
                 reading->pp_mv / 1000.0, reading->voltage_mv / 1000.0);
    return err == ESP_OK ? transmit(used) : err;
}
