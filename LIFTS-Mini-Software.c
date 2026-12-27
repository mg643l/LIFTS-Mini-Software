#include "board/board.h"
#include "bmp585/BMP585Sensor.h"
#include "lis3mdl/LIS3MDLSensor.h"
#include "lsm6dso32/LSM6DSO32Sensor.h"
#include "logging/data_logger.h"
#include "status/status.h"
#include "storage/format_flash.h"
#include "storage/w25q128.h"
#include "usb/usb.h"

#include "ff.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"

#include <stdint.h>

/* Hardware and timing configuration. */
#define BMP585_CS_PIN 11
#define LIS3MDL_CS_PIN 5
#define LSM6DSO32_CS_PIN 3
#define FLASH_CS_PIN 17
#define FORMAT_PRESS_COUNT 5
#define FORMAT_PRESS_GAP_MS 1000
#define SENSOR_INTERVAL_MS 1000
#define STATUS_INTERVAL_MS 5000

static void initialise_chip_select_pins(void) {
    const uint chip_select_pins[] = {
        BMP585_CS_PIN,
        LIS3MDL_CS_PIN,
        LSM6DSO32_CS_PIN,
        FLASH_CS_PIN,
    };
    for (size_t i = 0; i < count_of(chip_select_pins); ++i) {
        gpio_init(chip_select_pins[i]);
        gpio_put(chip_select_pins[i], 1);
        gpio_set_dir(chip_select_pins[i], GPIO_OUT);
    }
}

int main(void) {
    /* Initialise board I/O before selecting the USB operating mode. */
    board_initialise();
    initialise_chip_select_pins();
    w25q128_set_cs_pin(FLASH_CS_PIN);

    bool mass_storage_mode = board_format_mode_active();
    if (!usb_initialise(mass_storage_mode)) {
        status_report_error("TinyUSB initialisation failed");
        while (true) {
            board_error_led_update(true, board_now_ms());
            board_sleep_ms(1);
        }
    }

    /* Keep USB events serviced while the host accesses the flash volume. */
    if (mass_storage_mode) {
        while (true) {
            usb_task();
            board_sleep_ms(1);
        }
    }

    /* Initialise flash and mount its FAT volume for CSV logging. */
    if (!w25q128_initialise()) {
        status_report_fatfs_error("Flash initialisation", FR_NOT_READY);
    } else {
        FRESULT result = data_logger_start();
        if (result != FR_OK) {
            status_report_fatfs_error("Start logging", result);
        }
    }

    /* Initialise and configure the BMP585 for periodic measurements. */
    bmp585_sensor_t sensor;
    if (!bmp585_sensor_init(&sensor, BMP585_CS_PIN)) {
        usb_printf("BMP585 power-up check failed; attempting data reads\r\n");
    }
    if (!bmp585_configure(&sensor)) {
        usb_printf("BMP585 configuration failed\r\n");
    }

    /* Initialise and configure the LIS3MDL for periodic measurements. */
    lis3mdl_sensor_t magnetometer;
    if (!lis3mdl_sensor_init(&magnetometer, LIS3MDL_CS_PIN)) {
        usb_printf("LIS3MDL power-up check failed; attempting data reads\r\n");
    }
    if (!lis3mdl_configure(&magnetometer)) {
        usb_printf("LIS3MDL configuration failed\r\n");
    }

    /* Initialise and configure the LSM6DSO32 for periodic measurements. */
    lsm6dso32_sensor_t imu;
    if (!lsm6dso32_sensor_init(&imu, LSM6DSO32_CS_PIN)) {
        usb_printf("LSM6DSO32 power-up check failed; attempting data reads\r\n");
    }
    if (!lsm6dso32_configure(&imu)) {
        usb_printf("LSM6DSO32 configuration failed\r\n");
    }

    uint8_t press_count = 0;
    uint32_t last_press_ms = 0;
    absolute_time_t next_sensor = get_absolute_time();
    absolute_time_t next_status = make_timeout_time_ms(STATUS_INTERVAL_MS);

    /* Service USB, status reporting, button input, and sensor sampling. */
    while (true) {
        usb_task();
        status_report_pending();

        if (time_reached(next_status)) {
            next_status = delayed_by_ms(next_status, STATUS_INTERVAL_MS);
            status_print();
        }

        uint32_t now_ms = board_now_ms();
        board_error_led_update(status_has_error(), now_ms);

        /* Discard an incomplete format-button sequence after a timeout. */
        if (press_count > 0 &&
            (uint32_t)(now_ms - last_press_ms) > FORMAT_PRESS_GAP_MS) {
            press_count = 0;
        }

        /* A complete press sequence requests flash formatting. */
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

        /* Read and log all sensor samples at each scheduled interval. */
        if (time_reached(next_sensor)) {
            bmp585_data_t bmp_data;
            lis3mdl_data_t lis_data;
            lsm6dso32_data_t imu_data;
            bool bmp_ok = bmp585_read_data(&sensor, &bmp_data);
            bool lis_ok = lis3mdl_read_data(&magnetometer, &lis_data);
            bool imu_ok = lsm6dso32_read_data(&imu, &imu_data);

            if (!bmp_ok) {
                usb_printf("BMP585 data read failed\r\n");
            }
            if (!lis_ok) {
                usb_printf("LIS3MDL data read failed\r\n");
            }
            if (!imu_ok) {
                usb_printf("LSM6DSO32 data read failed\r\n");
            }

            if (bmp_ok && lis_ok && imu_ok && data_logger_is_open()) {
                FRESULT result = data_logger_write_sensor_row(
                    &bmp_data, &lis_data, &imu_data);
                if (result != FR_OK) {
                    status_report_fatfs_error("Write CSV row", result);
                    data_logger_close();
                }
            }

            /* Advance from the scheduled time and skip missed intervals. */
            next_sensor = delayed_by_ms(next_sensor, SENSOR_INTERVAL_MS);
            while (time_reached(next_sensor)) {
                next_sensor = delayed_by_ms(next_sensor, SENSOR_INTERVAL_MS);
            }
        }

        board_sleep_ms(1);
    }

    return 0;
}
