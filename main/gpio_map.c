#include "gpio_map.h"
#include "board.h"
#include "sdcard.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"

// ---------------------------------------------------------------------------
// Pins that must NOT be offered for re-programming on the Waveshare
// ESP32-C6-LCD-1.47 (ESP32-C6FH4, 4 MB in-package flash, 1.47" ST7789 LCD, TF slot).
//
//   LCD : MOSI=6  SCLK=7  CS=14  DC=15  RST=21  BL=22
//   TF  : MISO=5  MOSI=6  SCLK=7  CS=4        (SPI bus shared with the LCD)
//   RGB LED=8 (WS2812)   BOOT button=9   USB D-/D+ = 12/13   UART0 TX/RX = 16/17
//
// That leaves GPIO 0,1,2,3,10,11,18,19,20,23 free for servos / motors / joystick.
// ---------------------------------------------------------------------------
typedef struct {
    int8_t first;
    int8_t last;
    const char *reason;
} bad_range_t;

static const bad_range_t BAD_RANGES[] = {
    {6, 6, "LCD MOSI (on-board LCD)"},
    {7, 7, "LCD SCLK (on-board LCD)"},
    {12, 13, "native USB D-/D+ (used for USB port)"},
    {14, 14, "LCD chip select"},
    {15, 15, "LCD data/command"},
#if BOARD_UART0_CONSOLE
    {16, 17, "UART0 TX/RX (serial console)"},
#endif
    {21, 21, "LCD reset"},
    {22, 22, "LCD backlight"},
    {24, 30, "internal SPI flash"},
};

typedef struct {
    int8_t pin;
    const char *note;
} note_t;

static const note_t NOTES[] = {
    {0, "ADC1 capable (analog joystick axis)"},
    {1, "ADC1 capable (analog joystick axis)"},
    {2, "ADC1 capable (analog joystick axis)"},
    {3, "ADC1 capable (analog joystick axis)"},
    {4, "ADC1 capable (TF slot is off)"},
    {5, "ADC1 capable (TF slot is off)"},
    {8, "strapping pin + RGB LED: LED reacts, keep it low at reset"},
    {9, "BOOT button: do not hold low at reset"},
    {16, "free UART0 pin (console is on USB)"},
    {17, "free UART0 pin (console is on USB)"},
    {18, "digital only (no ADC)"},
    {19, "digital only (no ADC)"},
};

static uint8_t s_owner_kind[GPM_PIN_COUNT];
static int8_t s_owner_idx[GPM_PIN_COUNT];
static char s_owner_label[GPM_PIN_COUNT][14];
static bool s_ledc_used[GPM_LEDC_CH_COUNT];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void gpiomap_init(void)
{
    memset(s_owner_kind, 0, sizeof(s_owner_kind));
    memset(s_owner_idx, 0, sizeof(s_owner_idx));
    memset(s_owner_label, 0, sizeof(s_owner_label));
    memset(s_ledc_used, 0, sizeof(s_ledc_used));
}

const char *gpiomap_bad_reason(int pin)
{
    if (pin < 0 || pin >= GPM_PIN_COUNT) {
        return "pin number out of range";
    }
    for (size_t i = 0; i < sizeof(BAD_RANGES) / sizeof(BAD_RANGES[0]); i++) {
        if (pin >= BAD_RANGES[i].first && pin <= BAD_RANGES[i].last) {
            return BAD_RANGES[i].reason;
        }
    }
    // GPIO 4 / 5 belong to the TF slot until it is switched off with "sd off" (+ reboot).
    if ((pin == 4 || pin == 5) && sdcard_enabled()) {
        return pin == 4 ? "TF card CS - send 'sd off' and reboot to free GPIO 4+5"
                        : "TF card MISO - send 'sd off' and reboot to free GPIO 4+5";
    }
    return NULL;
}

bool gpiomap_is_safe(int pin)
{
    return gpiomap_bad_reason(pin) == NULL;
}

bool gpiomap_is_adc(int pin)
{
    // ESP32-C6: ADC1 channels 0..6 are GPIO0..GPIO6 (GPIO6 is the LCD; GPIO4/5 only once the TF slot is off).
    return gpiomap_is_safe(pin) && pin >= 0 && pin <= 6;
}

const char *gpiomap_note(int pin)
{
    for (size_t i = 0; i < sizeof(NOTES) / sizeof(NOTES[0]); i++) {
        if (NOTES[i].pin == pin) {
            return NOTES[i].note;
        }
    }
    return NULL;
}

bool gpiomap_can_use(int pin, gpm_owner_t kind, int idx, bool need_adc, char *err, size_t err_sz)
{
    const char *bad = gpiomap_bad_reason(pin);
    if (bad) {
        if (err) snprintf(err, err_sz, "GPIO %d not allowed: %s", pin, bad);
        return false;
    }
    if (need_adc && !gpiomap_is_adc(pin)) {
        if (err) snprintf(err, err_sz, "GPIO %d has no ADC1 - analog axes need GPIO 0-3 on this board", pin);
        return false;
    }
    bool ok = true;
    char who[14] = {0};
    portENTER_CRITICAL(&s_mux);
    if (s_owner_kind[pin] != GPM_OWNER_NONE &&
        !(s_owner_kind[pin] == kind && s_owner_idx[pin] == idx)) {
        ok = false;
        strlcpy(who, s_owner_label[pin], sizeof(who));
    }
    portEXIT_CRITICAL(&s_mux);
    if (!ok) {
        if (err) snprintf(err, err_sz, "GPIO %d already used by %s", pin, who);
        return false;
    }
    return true;
}

void gpiomap_claim(int pin, gpm_owner_t kind, int idx, const char *label)
{
    if (pin < 0 || pin >= GPM_PIN_COUNT) return;
    portENTER_CRITICAL(&s_mux);
    s_owner_kind[pin] = (uint8_t)kind;
    s_owner_idx[pin] = (int8_t)idx;
    strlcpy(s_owner_label[pin], label ? label : "?", sizeof(s_owner_label[pin]));
    portEXIT_CRITICAL(&s_mux);
}

void gpiomap_release(int pin)
{
    if (pin < 0 || pin >= GPM_PIN_COUNT) return;
    portENTER_CRITICAL(&s_mux);
    s_owner_kind[pin] = GPM_OWNER_NONE;
    s_owner_idx[pin] = 0;
    s_owner_label[pin][0] = 0;
    portEXIT_CRITICAL(&s_mux);
}

void gpiomap_release_kind(gpm_owner_t kind)
{
    portENTER_CRITICAL(&s_mux);
    for (int p = 0; p < GPM_PIN_COUNT; p++) {
        if (s_owner_kind[p] == kind) {
            s_owner_kind[p] = GPM_OWNER_NONE;
            s_owner_idx[p] = 0;
            s_owner_label[p][0] = 0;
        }
    }
    portEXIT_CRITICAL(&s_mux);
}

void gpiomap_release_owner(gpm_owner_t kind, int idx)
{
    portENTER_CRITICAL(&s_mux);
    for (int p = 0; p < GPM_PIN_COUNT; p++) {
        if (s_owner_kind[p] == kind && s_owner_idx[p] == idx) {
            s_owner_kind[p] = GPM_OWNER_NONE;
            s_owner_idx[p] = 0;
            s_owner_label[p][0] = 0;
        }
    }
    portEXIT_CRITICAL(&s_mux);
}

int gpiomap_alloc_ledc(void)
{
    int ch = -1;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < GPM_LEDC_CH_COUNT; i++) {
        if (!s_ledc_used[i]) {
            s_ledc_used[i] = true;
            ch = i;
            break;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    return ch;
}

void gpiomap_free_ledc(int ch)
{
    if (ch < 0 || ch >= GPM_LEDC_CH_COUNT) return;
    portENTER_CRITICAL(&s_mux);
    s_ledc_used[ch] = false;
    portEXIT_CRITICAL(&s_mux);
}

void gpiomap_emit(gpm_emit_fn emit, void *ctx)
{
    char line[160];
    size_t n;

    n = (size_t)snprintf(line, sizeof(line), "PINS:ok=");
    bool first = true;
    for (int p = 0; p < GPM_PIN_COUNT; p++) {
        if (!gpiomap_is_safe(p)) continue;
        n += (size_t)snprintf(line + n, sizeof(line) - n, "%s%d", first ? "" : ",", p);
        first = false;
    }
    emit(ctx, line);

    n = (size_t)snprintf(line, sizeof(line), "PINS:adc=");
    first = true;
    for (int p = 0; p < GPM_PIN_COUNT; p++) {
        if (!gpiomap_is_adc(p)) continue;
        n += (size_t)snprintf(line + n, sizeof(line) - n, "%s%d", first ? "" : ",", p);
        first = false;
    }
    emit(ctx, line);

    // Blocked pins, consecutive pins with the same reason merged into one line.
    for (int p = 0; p < GPM_PIN_COUNT;) {
        const char *why = gpiomap_bad_reason(p);
        if (!why) { p++; continue; }
        int q = p;
        while (q + 1 < GPM_PIN_COUNT) {
            const char *w2 = gpiomap_bad_reason(q + 1);
            if (!w2 || strcmp(w2, why) != 0) break;
            q++;
        }
        if (q == p) snprintf(line, sizeof(line), "PINBAD:%d|%s", p, why);
        else snprintf(line, sizeof(line), "PINBAD:%d-%d|%s", p, q, why);
        emit(ctx, line);
        p = q + 1;
    }
    // Notes only for pins that are actually usable right now.
    for (size_t i = 0; i < sizeof(NOTES) / sizeof(NOTES[0]); i++) {
        if (!gpiomap_is_safe(NOTES[i].pin)) continue;
        snprintf(line, sizeof(line), "PINNOTE:%d|%s", NOTES[i].pin, NOTES[i].note);
        emit(ctx, line);
    }
    emit(ctx, "PINSDONE");
}