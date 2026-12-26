#include "pico/stdlib.h"
#include "pico/rand.h"
#include "hardware/gpio.h"
#include "ff.h"
#include "storage/w25q128.h"
#include "usb/usb.h"

#include <stdio.h>
#include <string.h>

#define FORMAT_BUTTON_PIN 24
#define FORMAT_LED_PIN 6
#define FORMAT_PRESS_COUNT 5
#define FORMAT_PRESS_GAP_MS 1000
#define BUTTON_DEBOUNCE_MS 25
#define ERROR_LED_HALF_PERIOD_MS 500
#define SUCCESS_LED_BLINK_HALF_PERIOD_MS 100
#define FORMAT_SUCCESS_BLINK_COUNT 5
#define LOG_MAX_ROWS 100
#define LOG_FILE_COUNT 1000
#define LOG_INTERVAL_MS 1000
#define STATUS_INTERVAL_MS 5000
#define FAT_VOLUME_LABEL "0:LIFTS MINI"

static FATFS format_filesystem;
static FIL log_file;
static bool log_file_open;
static uint16_t log_row_count;
static char last_error_message[96];
static bool error_occurred;
static bool pending_error_report;
static bool button_raw_high;
static bool button_stable_high;
static uint32_t button_raw_changed_ms;
static bool error_led_on;
static uint32_t error_led_changed_ms;

static void report_error(const char *message) {
    snprintf(last_error_message, sizeof(last_error_message), "%s", message);
    error_occurred = true;
    pending_error_report = true;

    if (usb_cdc_connected() &&
        usb_printf("%s\r\n", last_error_message) >= 0) {
        pending_error_report = false;
    }
}

static void report_fatfs_error(const char *operation, FRESULT result) {
    char message[sizeof(last_error_message)];
    snprintf(message, sizeof(message), "%s failed (FatFs error %u)",
             operation, (unsigned int)result);
    report_error(message);
}

static void report_pending_error(void) {
    if (pending_error_report && usb_cdc_connected() &&
        usb_printf("%s\r\n", last_error_message) >= 0) {
        pending_error_report = false;
    }
}

static char uppercase_ascii(char character) {
    if (character >= 'a' && character <= 'z') {
        return (char)(character - 'a' + 'A');
    }
    return character;
}

static bool has_csv_extension(const char *filename) {
    size_t length = strlen(filename);
    return length >= 4 &&
           filename[length - 4] == '.' &&
           uppercase_ascii(filename[length - 3]) == 'C' &&
           uppercase_ascii(filename[length - 2]) == 'S' &&
           uppercase_ascii(filename[length - 1]) == 'V';
}

static void mark_log_number(const char *filename, bool used[LOG_FILE_COUNT]) {
    if (strlen(filename) != 10 ||
        uppercase_ascii(filename[0]) != 'L' ||
        uppercase_ascii(filename[1]) != 'O' ||
        uppercase_ascii(filename[2]) != 'G' ||
        uppercase_ascii(filename[6]) != '.' ||
        uppercase_ascii(filename[7]) != 'C' ||
        uppercase_ascii(filename[8]) != 'S' ||
        uppercase_ascii(filename[9]) != 'V' ||
        filename[3] < '0' || filename[3] > '9' ||
        filename[4] < '0' || filename[4] > '9' ||
        filename[5] < '0' || filename[5] > '9') {
        return;
    }

    unsigned int number = (unsigned int)(filename[3] - '0') * 100u +
                          (unsigned int)(filename[4] - '0') * 10u +
                          (unsigned int)(filename[5] - '0');
    used[number] = true;
}

static FRESULT scan_csv_files(bool used[LOG_FILE_COUNT]) {
    DIR directory;
    FILINFO entry;

    if (used != NULL) {
        memset(used, 0, sizeof(bool) * LOG_FILE_COUNT);
    }

    FRESULT result = f_opendir(&directory, "0:/");
    if (result != FR_OK) {
        return result;
    }

    while (true) {
        result = f_readdir(&directory, &entry);
        if (result != FR_OK || entry.fname[0] == '\0') {
            break;
        }
        if ((entry.fattrib & AM_DIR) != 0 || !has_csv_extension(entry.fname)) {
            continue;
        }

        mark_log_number(entry.fname, used);
    }

    FRESULT close_result = f_closedir(&directory);
    return result == FR_OK ? close_result : result;
}

static FRESULT create_log_file(void) {
    bool used[LOG_FILE_COUNT];
    FRESULT result = scan_csv_files(used);
    if (result != FR_OK) {
        return result;
    }

    char filename[16];
    for (unsigned int number = 0; number < LOG_FILE_COUNT; ++number) {
        if (used[number]) {
            continue;
        }

        snprintf(filename, sizeof(filename), "0:/LOG%03u.csv", number);
        result = f_open(&log_file, filename, FA_WRITE | FA_CREATE_NEW);
        if (result == FR_EXIST) {
            continue;
        }
        if (result != FR_OK) {
            return result;
        }

        log_file_open = true;
        log_row_count = 0;
        static const char header[] = "random_1,random_2\r\n";
        UINT bytes_written = 0;
        result = f_write(&log_file, header, sizeof(header) - 1,
                         &bytes_written);
        if (result == FR_OK && bytes_written != sizeof(header) - 1) {
            result = FR_DISK_ERR;
        }
        if (result == FR_OK) {
            result = f_sync(&log_file);
        }
        if (result != FR_OK) {
            f_close(&log_file);
            log_file_open = false;
            return result;
        }
        return FR_OK;
    }

    return FR_DENIED;
}

static FRESULT start_logging(void) {
    FRESULT result = f_mount(&format_filesystem, "0:", 1);
    if (result != FR_OK) {
        return result;
    }
    result = f_setlabel(FAT_VOLUME_LABEL);
    if (result != FR_OK) {
        return result;
    }
    return create_log_file();
}

static FRESULT write_random_row(void) {
    if (log_row_count >= LOG_MAX_ROWS) {
        return FR_OK;
    }

    char row[32];
    int length = snprintf(row, sizeof(row), "%lu,%lu\r\n",
                          (unsigned long)(get_rand_32() % 10u + 1u),
                          (unsigned long)(get_rand_32() % 10u + 1u));
    if (length < 0 || (size_t)length >= sizeof(row)) {
        return FR_INVALID_PARAMETER;
    }

    UINT bytes_written = 0;
    FRESULT result = f_write(&log_file, row, (UINT)length, &bytes_written);
    if (result == FR_OK && bytes_written != (UINT)length) {
        result = FR_DISK_ERR;
    }
    if (result == FR_OK) {
        result = f_sync(&log_file);
        if (result == FR_OK) {
            log_row_count++;
        }
    }
    return result;
}

static void initialize_button_and_led(void) {
    gpio_init(FORMAT_BUTTON_PIN);
    gpio_set_dir(FORMAT_BUTTON_PIN, GPIO_IN);
    gpio_pull_up(FORMAT_BUTTON_PIN);
    sleep_ms(BUTTON_DEBOUNCE_MS);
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
    result = f_mount(&format_filesystem, "0:", 1);
    if (result != FR_OK) {
        return result;
    }
    return f_setlabel(FAT_VOLUME_LABEL);
}

static void blink_success(void) {
    for (int i = 0; i < FORMAT_SUCCESS_BLINK_COUNT; ++i) {
        gpio_put(FORMAT_LED_PIN, 1);
        sleep_ms(SUCCESS_LED_BLINK_HALF_PERIOD_MS);
        gpio_put(FORMAT_LED_PIN, 0);
        sleep_ms(SUCCESS_LED_BLINK_HALF_PERIOD_MS);
    }
}

static void update_error_led(uint32_t now_ms) {
    if (!error_occurred) {
        return;
    }

    if ((uint32_t)(now_ms - error_led_changed_ms) >=
        ERROR_LED_HALF_PERIOD_MS) {
        error_led_on = !error_led_on;
        error_led_changed_ms = now_ms;
        gpio_put(FORMAT_LED_PIN, error_led_on);
    }
}

int main(void) {
    initialize_button_and_led();
    bool mass_storage_mode = !gpio_get(FORMAT_BUTTON_PIN);
    if (!usb_init(mass_storage_mode)) {
        report_error("TinyUSB initialization failed");
        while (true) {
            update_error_led(to_ms_since_boot(get_absolute_time()));
            sleep_ms(1);
        }
    }

    if (mass_storage_mode) {
        while (true) {
            usb_task();
            sleep_ms(1);
        }
    }

    if (!w25q128_init()) {
        report_fatfs_error("Flash initialization", FR_NOT_READY);
    } else {
        FRESULT result = start_logging();
        if (result != FR_OK) {
            report_fatfs_error("Start logging", result);
        }
    }

    uint8_t press_count = 0;
    uint32_t last_press_ms = 0;

    absolute_time_t next_log = make_timeout_time_ms(LOG_INTERVAL_MS);
    absolute_time_t next_status = make_timeout_time_ms(STATUS_INTERVAL_MS);
    while (true) {
        usb_task();
        report_pending_error();

        if (time_reached(next_status)) {
            next_status = delayed_by_ms(next_status, STATUS_INTERVAL_MS);
            if (usb_cdc_connected()) {
                usb_printf("%s\r\n", error_occurred
                                        ? last_error_message
                                        : "All systems okay");
            }
        }

        uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        update_error_led(now_ms);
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
                gpio_put(FORMAT_LED_PIN, 1);
                if (log_file_open) {
                    FRESULT close_result = f_close(&log_file);
                    log_file_open = false;
                    if (close_result != FR_OK) {
                        report_fatfs_error("Close log file", close_result);
                        gpio_put(FORMAT_LED_PIN, 0);
                        sleep_ms(1);
                        continue;
                    }
                }

                if (!w25q128_init()) {
                    report_error("Format cancelled: W25Q128JV not detected");
                    gpio_put(FORMAT_LED_PIN, 0);
                } else {
                    usb_printf("Formatting flash...\r\n");
                    FRESULT result = format_flash();
                    if (result == FR_OK) {
                        usb_printf("Format complete\r\n");
                        result = create_log_file();
                        if (result != FR_OK) {
                            report_fatfs_error("Create log file", result);
                            gpio_put(FORMAT_LED_PIN, 0);
                        } else if (!error_occurred) {
                            blink_success();
                        }
                    } else {
                        report_fatfs_error("Format flash", result);
                        gpio_put(FORMAT_LED_PIN, 0);
                    }
                }
            }
        }

        if (log_file_open && log_row_count < LOG_MAX_ROWS &&
            time_reached(next_log)) {
            FRESULT result = write_random_row();
            if (result != FR_OK) {
                report_fatfs_error("Write CSV row", result);
                f_close(&log_file);
                log_file_open = false;
            }
            next_log = delayed_by_ms(next_log, LOG_INTERVAL_MS);
            while (time_reached(next_log)) {
                next_log = delayed_by_ms(next_log, LOG_INTERVAL_MS);
            }
        }

        sleep_ms(1);
    }
}
