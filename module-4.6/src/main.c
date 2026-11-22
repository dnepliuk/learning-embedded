#include <inttypes.h>

#include "display.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "potentiometer.h"
#include "uart_dma.h"

#define SDA_PIN GPIO_NUM_9
#define SCL_PIN GPIO_NUM_8
#define I2C_TIMEOUT_MS 100

static const char *TAG = "pot_demo";
static i2c_master_bus_handle_t s_bus;

static esp_err_t init_i2c(void)
{
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = SDA_PIN,
        .scl_io_num = SCL_PIN,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        /* Keep the existing external 3.3 V pull-ups from modules 4.3/4.4. */
        .flags.enable_internal_pullup = false,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&config, &s_bus), TAG, "I2C init failed");
    if (!gpio_get_level(SDA_PIN) || !gpio_get_level(SCL_PIN)) {
        ESP_LOGE(TAG, "I2C held LOW: SDA=%d SCL=%d. Check wiring and 3.3 V pull-ups.",
                 gpio_get_level(SDA_PIN), gpio_get_level(SCL_PIN));
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

static esp_err_t find_oled(uint8_t *address)
{
    const uint8_t candidates[] = {0x3c, 0x3d};
    for (unsigned i = 0; i < sizeof candidates / sizeof candidates[0]; ++i) {
        if (i2c_master_probe(s_bus, candidates[i], I2C_TIMEOUT_MS) == ESP_OK) {
            *address = candidates[i];
            return ESP_OK;
        }
    }
    ESP_LOGE(TAG, "OLED not found at 0x3C or 0x3D. Check power, GND, SDA=9, SCL=8.");
    return ESP_ERR_NOT_FOUND;
}

/* After UHCI takes over UART0, all runtime diagnostics use that same DMA path.
 * In a TX timeout, uart_dma refuses further writes and retains its live buffer. */
static void stop_on_error(const char *stage, esp_err_t reason, bool uart_usable)
{
    potentiometer_deinit();
    if (uart_usable) {
        const esp_err_t tx_err = uart_dma_send_status(stage, reason);
        if (tx_err != ESP_OK) uart_usable = false;
    }
    const esp_err_t display_err = display_show_message(stage, esp_err_to_name(reason));
    if (display_err != ESP_OK && uart_usable) {
        /* Best-effort report when both acquisition/display have already stopped. */
        (void)uart_dma_send_status("OLED ERROR", display_err);
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Module 4.6: GPIO%d -> ADC DMA -> UART DMA + OLED", POT_GPIO);
    ESP_LOGI(TAG, "OLED: SDA=GPIO9 SCL=GPIO8, I2C=100 kHz");

    if (init_i2c() != ESP_OK) return;
    uint8_t address = 0;
    if (find_oled(&address) != ESP_OK) return;

    esp_err_t err = display_init(s_bus, address);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SSD1306 init failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "SSD1306 128x64 initialized at 0x%02X", (unsigned)address);

    err = display_show_message("DMA STARTING", "GPIO1 - UART0");
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OLED update failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "Handing UART0 to UHCI DMA at 115200 baud; runtime output is RAW + STAT.");
    /* Avoid interleaving normal console writes with UHCI on the same UART.
     * Boot/init messages above are normal logs; all measurements below use DMA. */
    esp_log_level_set("*", ESP_LOG_NONE);
    err = uart_dma_init();
    if (err != ESP_OK) {
        esp_log_level_set("*", ESP_LOG_INFO);
        ESP_LOGE(TAG, "UART DMA init failed: %s", esp_err_to_name(err));
        ESP_ERROR_CHECK_WITHOUT_ABORT(display_show_message("UART INIT ERROR", "CHECK SERIAL"));
        return;
    }
    err = potentiometer_init();
    if (err != ESP_OK) { stop_on_error("ADC INIT ERROR", err, true); return; }
    err = uart_dma_send_status("READY ADC=1000S/s UART=115200 N=256", ESP_OK);
    if (err != ESP_OK) { stop_on_error("UART DMA ERROR", err, false); return; }

    uint32_t sequence = 0;
    static potentiometer_reading_t reading;
    for (;;) {
        err = potentiometer_read(&reading);
        if (err != ESP_OK) {
            stop_on_error("ADC READ ERROR", err, true);
            return;
        }
        err = uart_dma_send_window(&reading, sequence);
        if (err != ESP_OK) {
            stop_on_error("UART DMA ERROR", err, false);
            return;
        }
        /* OLED every second window (~512 ms); every sample is sent over UART.
         * DMA acquisition continues during both UART wait and I2C refresh. */
        if ((sequence & 1u) == 0) {
            err = display_show_potentiometer(&reading);
            if (err != ESP_OK) { stop_on_error("OLED ERROR", err, true); return; }
        }
        ++sequence;
    }
}
