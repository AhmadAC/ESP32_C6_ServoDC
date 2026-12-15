#include "lcd.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_timer.h"

#include "ble_link.h"
#include "board.h"
#include "espnow_servo.h"
#include "joystick.h"
#include "lcd_font.h"
#include "motor.h"
#include "sdcard.h"
#include "servo.h"
#include "hid_mouse.h"

static const char *TAG = "LCD";

#define LCD_W 172
#define LCD_H 320
#define LCD_COL_OFFSET 34          // 172 of the ST7789's 240 columns are wired to the glass

static esp_lcd_panel_io_handle_t s_io = NULL;
static SemaphoreHandle_t s_done = NULL;   // pixel transfer finished
static SemaphoreHandle_t s_lock = NULL;   // one task draws at a time
static uint8_t *s_rowbuf = NULL;          // one text row: 172 x 16 pixels RGB565
static bool s_ok = false;
static uint32_t s_tx_fail = 0;            // failed / timed-out pixel transfers since boot
static int s_bl_level = -1;               // last raw level written to the backlight pin
#define LCD_PCLK_HZ (20 * 1000 * 1000)    // 20 MHz: plenty for text rows, far more forgiving than 40 MHz

static char s_txt[LCD_ROWS][LCD_COLS + 1];
static uint16_t s_fg[LCD_ROWS], s_bg[LCD_ROWS];

static bool IRAM_ATTR on_color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *ev, void *ctx)
{
    (void)io; (void)ev; (void)ctx;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_done, &woken);
    return woken == pdTRUE;
}

// Fully take over a pin as a push-pull GPIO output. gpio_set_direction() alone does NOT select the GPIO
// function in the IO MUX, so a pad that powers up in another function would never move.
static void out_pin(int pin, int level)
{
    gpio_reset_pin((gpio_num_t)pin);
    gpio_set_pull_mode((gpio_num_t)pin, GPIO_FLOATING);
    gpio_set_direction((gpio_num_t)pin, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)pin, level);
}

static void backlight_raw(int level)
{
    s_bl_level = level ? 1 : 0;
    gpio_set_level((gpio_num_t)BOARD_LCD_BL, s_bl_level);
}

static void cmd(uint8_t c, const uint8_t *data, size_t len)
{
    esp_lcd_panel_io_tx_param(s_io, c, data, len);
}

#define CMD(c, ...) do { const uint8_t d_[] = {__VA_ARGS__}; cmd((c), d_, sizeof(d_)); } while (0)

static void set_window(int x0, int y0, int x1, int y1)
{
    x0 += LCD_COL_OFFSET;
    x1 += LCD_COL_OFFSET;
    CMD(0x2A, (uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)(x1 >> 8), (uint8_t)x1);
    CMD(0x2B, (uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)(y1 >> 8), (uint8_t)y1);
}

// Send the 172 x 16 pixel row buffer to the window that was set just before.
static void send_rowbuf(void)
{
    xSemaphoreTake(s_done, 0);
    esp_err_t e = esp_lcd_panel_io_tx_color(s_io, 0x2C, s_rowbuf, (size_t)LCD_W * LCD_FONT_H * 2);
    if (e != ESP_OK) {
        if (s_tx_fail++ < 3) ESP_LOGW(TAG, "pixel transfer failed: %s", esp_err_to_name(e));
    } else if (xSemaphoreTake(s_done, pdMS_TO_TICKS(200)) != pdTRUE) {
        if (s_tx_fail++ < 3) ESP_LOGW(TAG, "pixel transfer timed out");
    }
}

static void draw_row(int row, const char *txt, uint16_t fg, uint16_t bg)
{
    const uint8_t fh = fg >> 8, fl = fg & 0xFF, bh = bg >> 8, bl = bg & 0xFF;
    size_t len = strlen(txt);

    for (int y = 0; y < LCD_FONT_H; y++) {
        uint8_t *p = s_rowbuf + (size_t)y * LCD_W * 2;
        for (int col = 0; col < LCD_COLS; col++) {
            char ch = (size_t)col < len ? txt[col] : ' ';
            if (ch < LCD_FONT_FIRST || ch > LCD_FONT_LAST) ch = '?';
            uint8_t bits = LCD_FONT[ch - LCD_FONT_FIRST][y];
            for (int x = 0; x < LCD_FONT_W; x++) {
                bool on = bits & (0x80 >> x);
                *p++ = on ? fh : bh;
                *p++ = on ? fl : bl;
            }
        }
        for (int x = LCD_COLS * LCD_FONT_W; x < LCD_W; x++) {   // right-hand 4 px margin
            *p++ = bh;
            *p++ = bl;
        }
    }

    set_window(0, row * LCD_FONT_H, LCD_W - 1, row * LCD_FONT_H + LCD_FONT_H - 1);
    send_rowbuf();
}

void lcd_print(int row, uint16_t fg, uint16_t bg, const char *fmt, ...)
{
    if (!s_ok || row < 0 || row >= LCD_ROWS) return;
    char tmp[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    tmp[LCD_COLS] = 0;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (strcmp(tmp, s_txt[row]) != 0 || s_fg[row] != fg || s_bg[row] != bg) {
        strcpy(s_txt[row], tmp);
        s_fg[row] = fg;
        s_bg[row] = bg;
        draw_row(row, tmp, fg, bg);
    }
    xSemaphoreGive(s_lock);
}

void lcd_clear(void)
{
    if (!s_ok) return;
    for (int r = 0; r < LCD_ROWS; r++) {
        s_txt[r][0] = 1;            // force a redraw
        lcd_print(r, LCD_WHITE, LCD_BLACK, "%s", "");
    }
}

// ---- panel bring-up ---------------------------------------------------------------------------------
static void fill_screen_locked(uint16_t color)
{
    const uint8_t hi = color >> 8, lo = color & 0xFF;
    for (size_t i = 0; i < (size_t)LCD_W * LCD_FONT_H; i++) {
        s_rowbuf[i * 2] = hi;
        s_rowbuf[i * 2 + 1] = lo;
    }
    for (int row = 0; row < LCD_ROWS; row++) {
        set_window(0, row * LCD_FONT_H, LCD_W - 1, row * LCD_FONT_H + LCD_FONT_H - 1);
        send_rowbuf();
    }
}

static void redraw_all_locked(void)
{
    for (int r = 0; r < LCD_ROWS; r++) draw_row(r, s_txt[r], s_fg[r], s_bg[r]);
}

// Hardware reset + ST7789 power-up sequence (172 x 320 IPS glass). Can be repeated at any time.
static void panel_power_up(void)
{
    gpio_set_level((gpio_num_t)BOARD_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level((gpio_num_t)BOARD_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level((gpio_num_t)BOARD_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));

    cmd(0x01, NULL, 0);                         // software reset
    vTaskDelay(pdMS_TO_TICKS(150));
    cmd(0x11, NULL, 0);                         // sleep out
    vTaskDelay(pdMS_TO_TICKS(120));
    CMD(0x3A, 0x55);                            // 16-bit colour (RGB565)
    CMD(0x36, 0x00);                            // portrait, RGB order
    CMD(0xB2, 0x0C, 0x0C, 0x00, 0x33, 0x33);    // porch
    CMD(0xB7, 0x35);                            // gate control
    CMD(0xBB, 0x35);                            // VCOM
    CMD(0xC0, 0x2C);
    CMD(0xC2, 0x01);
    CMD(0xC3, 0x13);                            // VRH
    CMD(0xC4, 0x20);
    CMD(0xC6, 0x0F);                            // 60 Hz
    CMD(0xD0, 0xA4, 0xA1);
    CMD(0xD6, 0xA1);
    CMD(0xE0, 0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F, 0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23);
    CMD(0xE1, 0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F, 0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23);
    cmd(0x21, NULL, 0);                         // inversion on (needed by this IPS panel)
    cmd(0x13, NULL, 0);                         // normal display mode
    cmd(0x29, NULL, 0);                         // display on
    vTaskDelay(pdMS_TO_TICKS(30));
}

void lcd_init(void)
{
    s_done = xSemaphoreCreateBinary();
    s_lock = xSemaphoreCreateMutex();
    s_rowbuf = (uint8_t *)heap_caps_malloc((size_t)LCD_W * LCD_FONT_H * 2, MALLOC_CAP_DMA);
    if (!s_done || !s_lock || !s_rowbuf) {
        ESP_LOGE(TAG, "out of memory, LCD disabled");
        return;
    }
    if (board_spi_init() != ESP_OK) return;

    // Backlight off while the panel starts; RST high.
    out_pin(BOARD_LCD_BL, BOARD_LCD_BL_OFF_LEVEL);
    s_bl_level = BOARD_LCD_BL_OFF_LEVEL;
    out_pin(BOARD_LCD_RST, 1);

    esp_lcd_panel_io_spi_config_t io = {};
    io.cs_gpio_num = BOARD_LCD_CS;
    io.dc_gpio_num = BOARD_LCD_DC;
    io.spi_mode = 0;
    io.pclk_hz = LCD_PCLK_HZ;
    io.trans_queue_depth = 4;
    io.lcd_cmd_bits = 8;
    io.lcd_param_bits = 8;
    io.on_color_trans_done = on_color_done;
    esp_err_t e = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_SPI_HOST, &io, &s_io);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "panel io failed: %s", esp_err_to_name(e));
        return;
    }

    panel_power_up();
    s_ok = true;

    // Proof of life: backlight on and a quick red / green / blue flash, then the text screen.
    backlight_raw(BOARD_LCD_BL_ON_LEVEL);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const uint16_t flash[3] = {LCD_RED, LCD_GREEN, LCD_BLUE};
    for (int i = 0; i < 3; i++) {
        fill_screen_locked(flash[i]);
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    xSemaphoreGive(s_lock);

    lcd_clear();
    lcd_print(0, LCD_WHITE, LCD_NAVY, " ESP32-C6 Servo/DC");
    lcd_print(2, LCD_YELLOW, LCD_BLACK, "Starting...");
    ESP_LOGI(TAG, "ST7789 172x320 ready (SCLK %d MOSI %d CS %d DC %d RST %d BL %d @ %d MHz, tx errors: %u)",
             BOARD_PIN_SCLK, BOARD_PIN_MOSI, BOARD_LCD_CS, BOARD_LCD_DC, BOARD_LCD_RST, BOARD_LCD_BL,
             LCD_PCLK_HZ / 1000000, (unsigned)s_tx_fail);
}

// ---- diagnostics (serial / BLE command "lcd ...") -------------------------------------------------
void lcd_backlight_raw(int level)
{
    if (!s_ok) return;
    backlight_raw(level);
}

void lcd_reinit(void)
{
    if (!s_ok) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    panel_power_up();
    redraw_all_locked();
    xSemaphoreGive(s_lock);
    backlight_raw(BOARD_LCD_BL_ON_LEVEL);
}

void lcd_selftest(void)
{
    if (!s_ok) return;
    backlight_raw(BOARD_LCD_BL_ON_LEVEL);
    const uint16_t cols[5] = {LCD_RED, LCD_GREEN, LCD_BLUE, LCD_WHITE, LCD_BLACK};
    for (int i = 0; i < 5; i++) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        fill_screen_locked(cols[i]);
        xSemaphoreGive(s_lock);
        vTaskDelay(pdMS_TO_TICKS(700));
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    redraw_all_locked();
    xSemaphoreGive(s_lock);
}

void lcd_info(char *out, size_t n)
{
    snprintf(out, n, "init=%s bl_pin=%d bl_level=%d tx_errors=%u pclk=%dMHz", s_ok ? "ok" : "FAILED", BOARD_LCD_BL,
             s_bl_level, (unsigned)s_tx_fail, LCD_PCLK_HZ / 1000000);
}

// ---- status screen --------------------------------------------------------------------------------
static int split(char *s, char **f, int max)
{
    int n = 0;
    f[n++] = s;
    for (; *s; s++) {
        if (*s == ',' && n < max) {
            *s = 0;
            f[n++] = s + 1;
        }
    }
    return n;
}

#define ROW_SERVO0 7
#define ROW_SERVO_MAX 7        // rows 7..13
#define ROW_MOTOR0 14
#define ROW_MOTOR_MAX 6        // rows 14..19

// The servo / motor dumps run while those modules hold their locks, so the callbacks only COLLECT text;
// the (slow) SPI drawing happens afterwards.
typedef struct {
    char servo[ROW_SERVO_MAX][LCD_COLS + 1];
    char motor[ROW_MOTOR_MAX][LCD_COLS + 1];
    bool motor_on[ROW_MOTOR_MAX];
    int n_servo, n_motor;
} dump_ctx_t;

static void on_servo_line(void *ctx, const char *line)
{
    dump_ctx_t *d = (dump_ctx_t *)ctx;
    if (strncmp(line, "SRV:", 4) != 0 || d->n_servo >= ROW_SERVO_MAX) return;
    char buf[96];
    strlcpy(buf, line, sizeof(buf));
    char *f[10];
    if (split(buf, f, 10) < 10 || atoi(f[1]) != 1) return;
    snprintf(d->servo[d->n_servo++], LCD_COLS + 1, "S%d G%-2d %-9.9s %3d", atoi(f[0] + 4), atoi(f[2]), f[9], atoi(f[4]));
}

static void on_motor_line(void *ctx, const char *line)
{
    dump_ctx_t *d = (dump_ctx_t *)ctx;
    if (strncmp(line, "MTR:", 4) != 0 || d->n_motor >= ROW_MOTOR_MAX) return;
    char buf[112];
    strlcpy(buf, line, sizeof(buf));
    char *f[9];
    if (split(buf, f, 9) < 9 || atoi(f[1]) != 1) return;
    int spd = atoi(f[7]);
    d->motor_on[d->n_motor] = spd != 0;
    snprintf(d->motor[d->n_motor++], LCD_COLS + 1, "M%d %-12.12s %+4d%%", atoi(f[0] + 4), f[8], spd);
}

static void status_task(void *arg)
{
    (void)arg;
    static dump_ctx_t d;
    for (;;) {
        lcd_print(0, LCD_WHITE, LCD_NAVY, " ESP32-C6 Servo/DC");
        lcd_print(1, LCD_CYAN, LCD_BLACK, "%s", ble_link_get_name());

        bool conn = ble_link_connected();
        lcd_print(2, conn ? LCD_GREEN : LCD_YELLOW, LCD_BLACK, "BLE: %s%s", conn ? "connected" : "advertising",
                  hid_ble_connected() ? " +HID" : "");

        bool watch = espnow_servo_peer_active();
        lcd_print(3, watch ? LCD_GREEN : LCD_GRAY, LCD_BLACK, "Watch: %s", watch ? "linked (ch 1)" : "waiting");

        char sd[40];
        sdcard_short_info(sd, sizeof(sd));
        lcd_print(4, sdcard_mounted() ? LCD_GREEN : LCD_GRAY, LCD_BLACK, "SD: %s", sd);

        int64_t up = esp_timer_get_time() / 1000000;
        lcd_print(5, LCD_WHITE, LCD_BLACK, "Joy:%s %02d:%02d:%02d", joy_active() ? "on " : "off",
                  (int)(up / 3600), (int)((up / 60) % 60), (int)(up % 60));
        lcd_print(6, LCD_GRAY, LCD_BLACK, "---------------------");

        memset(&d, 0, sizeof(d));
        servo_dump(on_servo_line, &d);
        motor_dump(on_motor_line, &d);

        for (int i = 0; i < ROW_SERVO_MAX; i++) {
            if (i < d.n_servo) lcd_print(ROW_SERVO0 + i, LCD_GREEN, LCD_BLACK, "%s", d.servo[i]);
            else if (i == 0) lcd_print(ROW_SERVO0, LCD_GRAY, LCD_BLACK, "(no servos)");
            else lcd_print(ROW_SERVO0 + i, LCD_WHITE, LCD_BLACK, "%s", "");
        }
        for (int i = 0; i < ROW_MOTOR_MAX; i++) {
            if (i < d.n_motor) lcd_print(ROW_MOTOR0 + i, d.motor_on[i] ? LCD_ORANGE : LCD_GRAY, LCD_BLACK, "%s", d.motor[i]);
            else if (i == 0) lcd_print(ROW_MOTOR0, LCD_GRAY, LCD_BLACK, "(no DC motors)");
            else lcd_print(ROW_MOTOR0 + i, LCD_WHITE, LCD_BLACK, "%s", "");
        }

        vTaskDelay(pdMS_TO_TICKS(400));
    }
}

void lcd_status_start(void)
{
    if (!s_ok) return;
    xTaskCreate(status_task, "lcd_status", 5120, NULL, 2, NULL);
}
