#include "board/board.h"
#include "board/spi_bus.h"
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
#include "pico/multicore.h"
#include "pico/util/queue.h"

#include <stdatomic.h>
#include <stdint.h>

/* Hardware and timing configuration. */
#define BMP585_CS_PIN 11
#define LIS3MDL_CS_PIN 5
#define LSM6DSO32_CS_PIN 3
#define FLASH_CS_PIN 17
#define FORMAT_PRESS_COUNT 5
#define FORMAT_PRESS_GAP_MS 1000
#define SENSOR_INTERVAL_MS 10
#define STATUS_INTERVAL_MS 5000
#define SENSOR_QUEUE_CAPACITY 512

typedef struct {
    uint64_t timestamp_ms;
    uint8_t error_flags;
    bmp585_data_t bmp_data;
    lis3mdl_data_t lis_data;
    lsm6dso32_data_t imu_data;
} sensor_sample_t;

#define SENSOR_ERROR_BMP (1u << 0)
#define SENSOR_ERROR_LIS (1u << 1)
#define SENSOR_ERROR_IMU (1u << 2)

static queue_t sensor_sample_queue;
static atomic_bool sensor_queue_overflow = ATOMIC_VAR_INIT(false);
static bmp585_sensor_t bmp_sensor;
static lis3mdl_sensor_t magnetometer;
static lsm6dso32_sensor_t imu;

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

static void sensor_sampling_task(void) {
    absolute_time_t next_sample = get_absolute_time();

    while (true) {
        busy_wait_until(next_sample);

        sensor_sample_t sample = {0};
        sample.timestamp_ms = time_us_64() / 1000;
        if (!bmp585_read_data(&bmp_sensor, &sample.bmp_data)) {
            sample.error_flags |= SENSOR_ERROR_BMP;
        }
        if (!lis3mdl_read_data(&magnetometer, &sample.lis_data)) {
            sample.error_flags |= SENSOR_ERROR_LIS;
        }
        if (!lsm6dso32_read_data(&imu, &sample.imu_data)) {
            sample.error_flags |= SENSOR_ERROR_IMU;
        }
        if (!queue_try_add(&sensor_sample_queue, &sample)) {
            atomic_store(&sensor_queue_overflow, true);
        }

        next_sample = delayed_by_ms(next_sample, SENSOR_INTERVAL_MS);
        while (time_reached(next_sample)) {
            next_sample = delayed_by_ms(next_sample, SENSOR_INTERVAL_MS);
        }
    }
}

int main(void) {
    /* Initialise board I/O before selecting the USB operating mode. */
    board_initialise();
    spi_bus_init();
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
            if (data_logger_is_full()) {
                status_report_error(
                    "Flash is full (99% capacity); logging stopped");
            } else {
                status_report_fatfs_error("Start logging", result);
            }
        }
    }

    /* Initialise and configure the BMP585 for periodic measurements. */
    if (!bmp585_sensor_init(&bmp_sensor, BMP585_CS_PIN)) {
        usb_printf("BMP585 power-up check failed; attempting data reads\r\n");
    }
    if (!bmp585_configure(&bmp_sensor)) {
        usb_printf("BMP585 configuration failed\r\n");
    }

    /* Initialise and configure the LIS3MDL for periodic measurements. */
    if (!lis3mdl_sensor_init(&magnetometer, LIS3MDL_CS_PIN)) {
        usb_printf("LIS3MDL power-up check failed; attempting data reads\r\n");
    }
    if (!lis3mdl_configure(&magnetometer)) {
        usb_printf("LIS3MDL configuration failed\r\n");
    }

    /* Initialise and configure the LSM6DSO32 for periodic measurements. */
    if (!lsm6dso32_sensor_init(&imu, LSM6DSO32_CS_PIN)) {
        usb_printf("LSM6DSO32 power-up check failed; attempting data reads\r\n");
    }
    if (!lsm6dso32_configure(&imu)) {
        usb_printf("LSM6DSO32 configuration failed\r\n");
    }

    queue_init(&sensor_sample_queue, sizeof(sensor_sample_t),
               SENSOR_QUEUE_CAPACITY);
    multicore_launch_core1(sensor_sampling_task);

    uint8_t press_count = 0;
    uint32_t last_press_ms = 0;
    absolute_time_t next_status = make_timeout_time_ms(STATUS_INTERVAL_MS);

    /* Service USB, status reporting, button input, and sensor sampling. */
    while (true) {
        usb_task();

        uint32_t now_ms = board_now_ms();
        /* Discard an incomplete format-button sequence after a timeout. */
        if (press_count > 0 &&
            (uint32_t)(now_ms - last_press_ms) > FORMAT_PRESS_GAP_MS) {
            press_count = 0;
        }

        /* A complete press sequence requests flash formatting. */
        if (board_format_button_pressed()) {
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

        status_report_pending();

        if (time_reached(next_status)) {
            next_status = delayed_by_ms(next_status, STATUS_INTERVAL_MS);
            status_print();
        }

        board_error_led_update(status_has_error(), now_ms);

        sensor_sample_t sample;
        bool sample_processed =
            queue_try_remove(&sensor_sample_queue, &sample);
        if (sample_processed) {
            if ((sample.error_flags & SENSOR_ERROR_BMP) != 0) {
                usb_printf("BMP585 data read failed\r\n");
            }
            if ((sample.error_flags & SENSOR_ERROR_LIS) != 0) {
                usb_printf("LIS3MDL data read failed\r\n");
            }
            if ((sample.error_flags & SENSOR_ERROR_IMU) != 0) {
                usb_printf("LSM6DSO32 data read failed\r\n");
            }

            if (sample.error_flags == 0 && data_logger_is_open()) {
                FRESULT result = data_logger_write_sensor_row(
                    sample.timestamp_ms, &sample.bmp_data, &sample.lis_data,
                    &sample.imu_data);
                if (result != FR_OK) {
                    if (data_logger_is_full()) {
                        status_report_error(
                            "Flash is full (99% capacity); logging stopped");
                    } else {
                        status_report_fatfs_error("Write CSV row", result);
                    }
                    data_logger_close();
                }
            }
        }
        if (atomic_exchange(&sensor_queue_overflow, false)) {
            status_report_error("Sensor sample queue overflow; samples were dropped");
        }

        if (!sample_processed) {
            board_sleep_ms(1);
        }
    }

    return 0;
}
