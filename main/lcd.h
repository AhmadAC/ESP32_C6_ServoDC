#pragma once
// 1.47" ST7789 LCD (172 x 320, portrait) used as a live status screen.
// Text only: 21 columns x 20 rows (8x16 font), drawn one row at a time so no frame buffer is needed.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LCD_COLS 21
#define LCD_ROWS 20

#define LCD_WHITE   0xFFFF
#define LCD_BLACK   0x0000
#define LCD_RED     0xF800
#define LCD_GREEN   0x07E0
#define LCD_BLUE    0x001F
#define LCD_CYAN    0x07FF
#define LCD_YELLOW  0xFFE0
#define LCD_ORANGE  0xFD20
#define LCD_GRAY    0x8410
#define LCD_NAVY    0x0010

// Never aborts: if the panel does not answer, every lcd_* call becomes a no-op.
void lcd_init(void);

// Print one row of text (cut / padded to 21 characters). Only redraws when the row changed.
void lcd_print(int row, uint16_t fg, uint16_t bg, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
void lcd_clear(void);

// Display settings, reachable from the serial console / BLE UART / web app as "lcd on|off|bl 0..100".
void lcd_set_power(bool on);                // off = display off + panel sleep + backlight off (RAM is kept)
bool lcd_is_on(void);
bool lcd_set_brightness(int pct);           // 0..100 %, stored in flash, applied at every boot; false = PWM unavailable (on/off only)
int lcd_get_brightness(void);
const char *lcd_backlight_mode(void);       // "gpio" (0 / 100 %), "pwm" (dimmed) or "fallback" (PWM failed)

// Diagnostics, reachable from the serial console / BLE UART as "lcd info|test|blraw 0|1|reinit".
void lcd_selftest(void);                    // red, green, blue, white, black full-screen fills, then the text screen
void lcd_backlight_raw(int level);          // drive the backlight pin directly (0 / 1) to check its polarity
void lcd_reinit(void);                      // hardware reset + full panel re-initialisation
void lcd_info(char *out, size_t n);

// Starts the task that refreshes the status screen (BLE, watch link, SD, servos, motors).
void lcd_status_start(void);

#ifdef __cplusplus
}
#endif
