#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "ff.h"
#include "storage/w25q128.h"
#include "usb/usb.h"

#define FORMAT_BUTTON_PIN 24
#define FORMAT_LED_PIN 6
#define FORMAT_PRESS_COUNT 5
#define FORMAT_PRESS_GAP_MS 1000
#define BUTTON_DEBOUNCE_MS 25
#define LED_BLINK_HALF_PERIOD_MS 100

static FATFS format_filesystem;
static bool button_raw_high;
static bool button_stable_high;
static uint32_t button_raw_changed_ms;

static void initialize_button_and_led(void) {
    gpio_init(FORMAT_BUTTON_PIN);
    gpio_set_dir(FORMAT_BUTTON_PIN, GPIO_IN);
    button_raw_high = gpio_get(FORMAT_BUTTON_PIN);
    button_stable_high = button_raw_high;
    button_raw_changed_ms = to_ms_since_boot(get_absolute_time());

    gpio_init(FORMAT_LED_PIN);
    gpio_put(FORMAT_LED_PIN, 0);
    gpio_set_dir(FORMAT_LED_PIN, GPIO_OUT);
}

static bool button_press_event(uint32_t now_ms) {
    bool raw_high = gpio_get(FORMAT_BUTTON_PIN);
    if (raw_high != button_raw_high) {
        button_raw_high = raw_high;
        button_raw_changed_ms = now_ms;
    }

    if (raw_high != button_stable_high &&
        (uint32_t)(now_ms - button_raw_changed_ms) >= BUTTON_DEBOUNCE_MS) {
        button_stable_high = raw_high;
        return !button_stable_high;
    }
    return false;
}

static FRESULT format_flash(void) {
    static BYTE work_buffer[FF_MAX_SS];
    const MKFS_PARM options = {
        .fmt = FM_FAT | FM_SFD,
        .n_fat = 2,
        .align = W25Q128_SECTOR_SIZE / 512,
        .n_root = 512,
        .au_size = 2048
    };

    FRESULT result = f_mount(&format_filesystem, "0:", 0);
    if (result != FR_OK) {
        return result;
    }

    result = f_mkfs("0:", &options, work_buffer, sizeof(work_buffer));
    if (result != FR_OK) {
        f_mount(NULL, "0:", 0);
        return result;
    }

    result = f_mount(NULL, "0:", 0);
    if (result != FR_OK) {
        return result;
    }
    return f_mount(&format_filesystem, "0:", 1);
}

static void blink_success(void) {
    for (int i = 0; i < FORMAT_PRESS_COUNT; ++i) {
        gpio_put(FORMAT_LED_PIN, 1);
        sleep_ms(LED_BLINK_HALF_PERIOD_MS);
        gpio_put(FORMAT_LED_PIN, 0);
        sleep_ms(LED_BLINK_HALF_PERIOD_MS);
    }
}

int main(void) {
    if (!usb_init()) {
        panic("TinyUSB initialization failed");
    }

    initialize_button_and_led();
    w25q128_init();
    uint8_t press_count = 0;
    uint32_t last_press_ms = 0;

    absolute_time_t next_read = get_absolute_time();
    while (true) {
        usb_task();

        uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        if (press_count > 0 &&
            (uint32_t)(now_ms - last_press_ms) > FORMAT_PRESS_GAP_MS) {
            press_count = 0;
        }

        if (button_press_event(now_ms)) {
            press_count++;
            last_press_ms = now_ms;
            usb_printf("Format gesture: %u/%u\r\n",
                       (unsigned int)press_count,
                       (unsigned int)FORMAT_PRESS_COUNT);

            if (press_count == FORMAT_PRESS_COUNT) {
                press_count = 0;
                if (!w25q128_init()) {
                    usb_printf("Format cancelled: W25Q128JV not detected\r\n");
                } else {
                    usb_printf("Formatting flash...\r\n");
                    FRESULT result = format_flash();
                    if (result == FR_OK) {
                        usb_printf("Format complete\r\n");
                        blink_success();
                    } else {
                        usb_printf("Format failed (FatFs error %u)\r\n",
                                   (unsigned int)result);
                    }
                }
            }
        }

        if (time_reached(next_read)) {
            uint8_t id[3];
            bool id_read = w25q128_read_jedec_id(id);

            if (usb_cdc_connected() && id_read) {
                const char *match =
                    id[0] == 0xEF && id[1] == 0x40 && id[2] == 0x18
                        ? " (W25Q128JV)"
                        : " (unexpected ID)";
                usb_printf("JEDEC ID: %02X %02X %02X%s\r\n",
                           id[0], id[1], id[2], match);
            } else if (usb_cdc_connected()) {
                usb_printf("JEDEC ID read failed\r\n");
            }

            next_read = make_timeout_time_ms(1000);
        }

        sleep_ms(1);
    }
}
