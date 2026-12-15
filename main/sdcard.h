#pragma once
// TF (micro-SD) card on the shared LCD SPI bus (CS = GPIO4).
// Used to back up / restore the whole configuration (servos, DC motors, joystick, BLE name).

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Mount the card at /sdcard. Never aborts: with no card (or a bad one) the firmware just runs without it.
bool sdcard_init(void);
bool sdcard_mounted(void);

// The TF slot owns GPIO 4 (CS) and GPIO 5 (MISO). "sd off" (stored in flash, applied after a reboot) stops the
// firmware from touching the slot, which makes GPIO 4 and 5 available as ordinary pins. "sd on" undoes it.
bool sdcard_enabled(void);
bool sdcard_set_enabled(bool on);

void sdcard_info(char *out, size_t n);          // "mounted SD16G 14.8 GB" / "no card"
void sdcard_short_info(char *out, size_t n);    // "14.8 GB" / "no card"   (fits the LCD)

// Files written to the card root: C6SERVO.BIN, C6MOTOR.BIN, C6JOY.BIN, C6NAME.TXT
bool sdcard_backup(char *msg, size_t n);
bool sdcard_restore(char *msg, size_t n);       // copies the files back into flash; reboot afterwards

#ifdef __cplusplus
}
#endif
