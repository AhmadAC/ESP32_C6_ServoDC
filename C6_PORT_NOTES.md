# Port to Waveshare ESP32-C6-LCD-1.47 (from ESP32-S3-Zero)

Target: ESP-IDF >= 5.3, `idf.py set-target esp32c6`. Verified: compiles cleanly with ESP-IDF v5.3.2 (not tested on hardware).

## Board wiring used by the firmware
| Part | GPIO |
|---|---|
| LCD (ST7789 172x320) | MOSI 6, SCLK 7, CS 14, DC 15, RST 21, BL 22 |
| TF card | MISO 5, MOSI 6, SCLK 7, CS 4 (SPI bus shared with the LCD) |
| RGB LED / BOOT | 8 / 9 |
| USB D- / D+, UART0 TX / RX | 12, 13 / 16, 17 |
| Free for servos, motors, joystick | 0, 1, 2, 3, 10, 11, 18, 19, 20, 23 (ADC: 0-3) |

This is the **non-touch** ESP32-C6-LCD-1.47. The Touch-LCD-1.47 variant has different pins.

## What changed
* `gpio_map.c/.h` - C6 pin table (31 GPIOs, ADC1 = GPIO0-3 usable, 6 LEDC channels instead of 8).
* `servo.c` - default servo GPIO 4 -> 10 (GPIO4 is the TF chip select); message says 6 PWM channels.
* `espnow_servo.c/.h` - SoftAP name ESP32C6-Servo, 11b/g/n only (same radio behaviour as the S3 for the watch), new `espnow_servo_peer_active()`.
* `ble_link.c/.h` - new `ble_link_connected()`; `store.h` default BLE name ESP32C6-Servo.
* `cmd.c` - S3-only download-mode register guarded (`bootloader` is not available on the C6); new commands `sd`, `sd_save`, `sd_load`.
* `main.cpp` - UART0 RX pull-up on GPIO17 (was 44), starts LCD + SD, no longer needs `usb_serial_jtag_is_driver_installed()` (missing in some 5.3.x releases).
* NEW `board.c/.h` (pins + shared SPI bus), `lcd.c/.h` + `lcd_font.h` (status screen), `sdcard.c/.h` (mount + backup/restore).
* `sdkconfig.defaults`, `CMakeLists.txt`, `main/CMakeLists.txt`, `.github/workflows/build.yml` - esp32c6 target.
* Web app (`Servo/`) - pin lists, default pins, names and hints for the C6.

## Flashing the prebuilt files (firmware/)
```
esptool.py --chip esp32c6 -p <PORT> -b 460800 write_flash 0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 esp32c6_lcd_servo_motor_controller.bin
```
Or build it yourself: `idf.py set-target esp32c6 && idf.py build flash monitor`.

## LCD screen
BLE name, BLE / HID state, watch link, SD card, joystick, uptime, then one line per servo and DC motor.

## TF card
Format FAT32. `sd_save` writes C6SERVO.BIN, C6MOTOR.BIN, C6JOY.BIN, C6NAME.TXT to the card root; `sd_load` restores them and reboots.
No card? Everything else runs normally.
