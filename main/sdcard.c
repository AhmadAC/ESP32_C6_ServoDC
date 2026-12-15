#include "sdcard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdspi_host.h"

#include "board.h"
#include "store.h"

static const char *TAG = "SD";
#define MOUNT_POINT "/sdcard"

static sdmmc_card_t *s_card = NULL;

typedef struct {
    const char *key;     // NVS key
    const char *file;    // 8.3 file name on the card
    bool is_string;
} item_t;

static const item_t ITEMS[] = {
    {"servos", MOUNT_POINT "/C6SERVO.BIN", false},
    {"motors", MOUNT_POINT "/C6MOTOR.BIN", false},
    {"joy",    MOUNT_POINT "/C6JOY.BIN",   false},
    {"bname",  MOUNT_POINT "/C6NAME.TXT",  true},
};
#define ITEM_COUNT (sizeof(ITEMS) / sizeof(ITEMS[0]))
#define MAX_FILE 4096

// Read once: the setting only takes effect at the next boot, so the pin map must not change while running.
bool sdcard_enabled(void)
{
    static int s_en = -1;
    if (s_en < 0) {
        char v[4] = {0};
        s_en = (store_get_str("sdoff", v, sizeof(v)) && v[0] == '1') ? 0 : 1;
    }
    return s_en == 1;
}

bool sdcard_set_enabled(bool on)
{
    return store_set_str("sdoff", on ? "0" : "1");
}

bool sdcard_init(void)
{
    if (s_card) return true;
    if (!sdcard_enabled()) {
        ESP_LOGI(TAG, "TF slot disabled ('sd off') - GPIO 4 and 5 are free pins");
        return false;
    }
    if (board_spi_init() != ESP_OK) return false;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = BOARD_SPI_HOST;
    host.max_freq_khz = 20000;

    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = BOARD_SPI_HOST;
    slot.gpio_cs = (gpio_num_t)BOARD_SD_CS;

    esp_vfs_fat_mount_config_t mc = {};
    mc.format_if_mount_failed = false;      // never wipe a card on our own
    mc.max_files = 4;
    mc.allocation_unit_size = 16 * 1024;

    esp_err_t e = esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot, &mc, &s_card);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "no usable TF card (%s) - running without SD", esp_err_to_name(e));
        s_card = NULL;
        return false;
    }
    ESP_LOGI(TAG, "TF card mounted: %s", s_card->cid.name);
    return true;
}

bool sdcard_mounted(void)
{
    return s_card != NULL;
}

static double card_gb(void)
{
    return (double)s_card->csd.capacity * s_card->csd.sector_size / (1024.0 * 1024.0 * 1024.0);
}

void sdcard_info(char *out, size_t n)
{
    if (!sdcard_enabled()) { snprintf(out, n, "disabled (sd off)"); return; }
    if (!s_card) { snprintf(out, n, "no card"); return; }
    snprintf(out, n, "mounted %s %.1f GB", s_card->cid.name, card_gb());
}

void sdcard_short_info(char *out, size_t n)
{
    if (!sdcard_enabled()) { snprintf(out, n, "off (GPIO4/5 free)"); return; }
    if (!s_card) { snprintf(out, n, "no card"); return; }
    snprintf(out, n, "%.1f GB ok", card_gb());
}

bool sdcard_backup(char *msg, size_t n)
{
    if (!s_card) { snprintf(msg, n, "no TF card mounted"); return false; }
    store_save_all_now();                   // make flash current first

    int saved = 0;
    for (size_t i = 0; i < ITEM_COUNT; i++) {
        const item_t *it = &ITEMS[i];
        uint8_t *buf = NULL;
        size_t len = 0;

        if (it->is_string) {
            char name[40] = {0};
            if (!store_get_str(it->key, name, sizeof(name)) || !name[0]) continue;
            len = strlen(name);
            buf = (uint8_t *)malloc(len + 1);
            if (!buf) continue;
            memcpy(buf, name, len);
        } else {
            if (!store_get_blob(it->key, NULL, &len) || len == 0 || len > MAX_FILE) continue;
            buf = (uint8_t *)malloc(len);
            if (!buf) continue;
            if (!store_get_blob(it->key, buf, &len)) { free(buf); continue; }
        }

        FILE *f = fopen(it->file, "wb");
        if (!f) {
            free(buf);
            snprintf(msg, n, "cannot write %s", it->file);
            return false;
        }
        size_t w = fwrite(buf, 1, len, f);
        fclose(f);
        free(buf);
        if (w != len) {
            snprintf(msg, n, "write error on %s (card full?)", it->file);
            return false;
        }
        saved++;
    }
    snprintf(msg, n, "backup done: %d file(s) on the TF card", saved);
    return saved > 0;
}

bool sdcard_restore(char *msg, size_t n)
{
    if (!s_card) { snprintf(msg, n, "no TF card mounted"); return false; }

    int loaded = 0;
    for (size_t i = 0; i < ITEM_COUNT; i++) {
        const item_t *it = &ITEMS[i];
        FILE *f = fopen(it->file, "rb");
        if (!f) continue;

        uint8_t *buf = (uint8_t *)malloc(MAX_FILE + 1);
        if (!buf) { fclose(f); continue; }
        size_t len = fread(buf, 1, MAX_FILE + 1, f);
        fclose(f);

        if (len > 0 && len <= MAX_FILE) {
            bool ok;
            if (it->is_string) {
                buf[len] = 0;
                ok = store_set_str(it->key, (const char *)buf);
            } else {
                ok = store_set_blob(it->key, buf, len);
            }
            if (ok) loaded++;
        }
        free(buf);
    }
    if (loaded == 0) {
        snprintf(msg, n, "no backup files found on the TF card (run sd_save first)");
        return false;
    }
    snprintf(msg, n, "restored %d file(s) from the TF card", loaded);
    return true;
}
