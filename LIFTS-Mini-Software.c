#include "board/board.h"
#include "logging/data_logger.h"
#include "status/status.h"
#include "storage/format_flash.h"
#include "storage/w25q128.h"
#include "usb/usb.h"

#include "ff.h"
#include "pico/stdlib.h"

#include <stdio.h>

/* Timing limits used by the format gesture and the two periodic tasks. */
#define FORMAT_PRESS_COUNT 5
#define FORMAT_PRESS_GAP_MS 1000
#define LOG_INTERVAL_MS 1000
#define STATUS_INTERVAL_MS 5000

int main(void) {
    /* Initialise the board hardware before selecting an operating mode. */
    board_initialise();

    bool mass_storage_mode = board_format_mode_active();
    if (!usb_initialise(mass_storage_mode)) {
        status_report_error("TinyUSB initialisation failed");
        while (true) {
            board_error_led_update(true, board_now_ms());
            board_sleep_ms(1);
        }
    }

    /* Holding the format button at startup exposes the flash as USB storage. */
    if (mass_storage_mode) {
        while (true) {
            usb_task();
            board_sleep_ms(1);
        }
    }

    /* Prepare the flash and create or open the current CSV log. */
    if (!w25q128_initialise()) {
        status_report_fatfs_error("Flash initialisation", FR_NOT_READY);
    } else {
        FRESULT result = data_logger_start();
        if (result != FR_OK) {
            status_report_fatfs_error("Start logging", result);
        }
    }

    /* Track repeated button presses and the timing of periodic tasks. */
    uint8_t press_count = 0;
    uint32_t last_press_ms = 0;
    absolute_time_t next_log = make_timeout_time_ms(LOG_INTERVAL_MS);
    absolute_time_t next_status = make_timeout_time_ms(STATUS_INTERVAL_MS);

    while (true) {
        usb_task();
        status_report_pending();

        if (time_reached(next_status)) {
            next_status = delayed_by_ms(next_status, STATUS_INTERVAL_MS);
            status_print();
        }

        uint32_t now_ms = board_now_ms();
        board_error_led_update(status_has_error(), now_ms);

        if (press_count > 0 &&
            (uint32_t)(now_ms - last_press_ms) > FORMAT_PRESS_GAP_MS) {
            press_count = 0;
        }

        if (board_format_button_pressed(now_ms)) {
            press_count++;
            last_press_ms = now_ms;
            usb_printf("Format gesture: %u/%u\r\n",
                       (unsigned int)press_count,
                       (unsigned int)FORMAT_PRESS_COUNT);

            if (press_count == FORMAT_PRESS_COUNT) {
                press_count = 0;
                format_flash();
            }
        }

        if (data_logger_is_open() && time_reached(next_log)) {
            FRESULT result = data_logger_write_random_row();
            if (result != FR_OK) {
                status_report_fatfs_error("Write CSV row", result);
                data_logger_close();
            }

            next_log = delayed_by_ms(next_log, LOG_INTERVAL_MS);
            while (time_reached(next_log)) {
                next_log = delayed_by_ms(next_log, LOG_INTERVAL_MS);
            }
        }

        board_sleep_ms(1);
    }

    return 0;
}
