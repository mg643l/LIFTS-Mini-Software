#include "storage/format_flash.h"

#include "board/board.h"
#include "logging/data_logger.h"
#include "status/status.h"
#include "storage/flash_diskio.h"
#include "storage/w25q128.h"
#include "usb/usb.h"

#include "ff.h"

/* Format the flash and prepare it for a new logging session. */
void format_flash(void) {
    /* Keep the LED on throughout the formatting operation. */
    board_led_set(true);

    FRESULT result = data_logger_close();
    if (result != FR_OK) {
        status_report_fatfs_error("Close log file", result);
        board_led_set(false);
        return;
    }

    if (!w25q128_initialise()) {
        status_report_error("Format cancelled: W25Q128JV not detected");
        board_led_set(false);
        return;
    }

    if (!flash_disk_format()) {
        status_report_error("Flash wear-level format initialization failed");
        board_led_set(false);
        return;
    }

    usb_printf("Formatting flash...\r\n");
    result = data_logger_format();
    if (result == FR_OK) {
        usb_printf("Format complete\r\n");
        result = data_logger_start();
        if (result != FR_OK) {
            if (data_logger_is_full()) {
                status_report_error(
                    "Flash is full (99% capacity); logging stopped");
            } else {
                status_report_fatfs_error("Create log file", result);
            }
            board_led_set(false);
        } else if (!status_has_error()) {
            board_success_blink();
        }
    } else {
        status_report_fatfs_error("Format flash", result);
        board_led_set(false);
    }
}
