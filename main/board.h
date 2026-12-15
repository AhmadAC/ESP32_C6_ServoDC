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
#define BOARD_LCD_BL_ON_LEVEL  1    // raw GPIO level that lights the backlight ("lcd bl 0|1" tests the polarity)
#define BOARD_LCD_BL_OFF_LEVEL 0

// TF card
#define BOARD_SD_CS      4

// Other on-board parts (kept free of the servo / motor / joystick pin map)
#define BOARD_PIN_RGB    8      // WS2812 RGB LED
#define BOARD_PIN_BOOT   9      // BOOT button

// 1 = the serial console also listens on UART0 (GPIO 16/17). The USB-C port is the console on this board and
// nothing is wired to GPIO 16/17, so they are left FREE for servos / motors / joystick (set to 1 to get UART0 back).
#define BOARD_UART0_CONSOLE 0

// Create the shared SPI bus once (safe to call several times).
esp_err_t board_spi_init(void);

#ifdef __cplusplus
}
#endif
