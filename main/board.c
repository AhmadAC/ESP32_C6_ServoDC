#include "board.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "sdcard.h"

static const char *TAG = "BOARD";
static bool s_spi_ready = false;

esp_err_t board_spi_init(void)
{
    if (s_spi_ready) return ESP_OK;

    // Keep both chip-selects high (deselected) before the bus comes alive.
    // gpio_reset_pin() also selects the GPIO function in the IO MUX (gpio_set_direction() alone does not).
    const bool sd = sdcard_enabled();      // "sd off": GPIO 4 / 5 belong to the user, do not touch them
    if (sd) {
        gpio_reset_pin((gpio_num_t)BOARD_SD_CS);
        gpio_set_direction((gpio_num_t)BOARD_SD_CS, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)BOARD_SD_CS, 1);
    }
    gpio_reset_pin((gpio_num_t)BOARD_LCD_CS);
    gpio_set_direction((gpio_num_t)BOARD_LCD_CS, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)BOARD_LCD_CS, 1);

    spi_bus_config_t bus = {};
    bus.mosi_io_num = BOARD_PIN_MOSI;
    bus.miso_io_num = sd ? BOARD_PIN_MISO : -1;
    bus.sclk_io_num = BOARD_PIN_SCLK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 6144;      // one 16-pixel text row (172 * 16 * 2 = 5504 bytes) per transfer

    esp_err_t e = spi_bus_initialize(BOARD_SPI_HOST, &bus, SPI_DMA_CH_AUTO);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus init failed: %s", esp_err_to_name(e));
        return e;
    }
    s_spi_ready = true;
    return ESP_OK;
}
