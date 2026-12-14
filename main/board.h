#pragma once
// Waveshare ESP32-C6-LCD-1.47 (ESP32-C6FH4, 4 MB flash) board definition.
// The 1.47" ST7789 LCD and the TF (micro-SD) slot share ONE SPI bus (SPI2).

#include "driver/spi_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_SPI_HOST   SPI2_HOST

// Shared SPI bus
#define BOARD_PIN_MOSI   6
#define BOARD_PIN_SCLK   7
#define BOARD_PIN_MISO   5      // TF card only (the LCD has no MISO)

// LCD (ST7789, 172 x 320)
#define BOARD_LCD_CS     14
#define BOARD_LCD_DC     15
#define BOARD_LCD_RST    21
#define BOARD_LCD_BL     22

// TF card
#define BOARD_SD_CS      4

// Other on-board parts (kept free of the servo / motor / joystick pin map)
#define BOARD_PIN_RGB    8      // WS2812 RGB LED
#define BOARD_PIN_BOOT   9      // BOOT button

// Create the shared SPI bus once (safe to call several times).
esp_err_t board_spi_init(void);

#ifdef __cplusplus
}
#endif
