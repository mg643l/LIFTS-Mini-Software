#include "lis3mdl/LIS3MDLSensor.h"

#include <stddef.h>

#include "board/spi_bus.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#define LIS3MDL_SPI spi0

#define LIS3MDL_REG_CTRL_REG1 0x20
#define LIS3MDL_REG_CTRL_REG2 0x21
#define LIS3MDL_REG_CTRL_REG3 0x22
#define LIS3MDL_REG_CTRL_REG4 0x23
#define LIS3MDL_REG_CTRL_REG5 0x24
#define LIS3MDL_REG_STATUS_REG 0x27
#define LIS3MDL_REG_OUT_X_L 0x28
#define LIS3MDL_WHO_AM_I_VALUE 0x3D

#define LIS3MDL_SPI_READ_MASK 0x80
#define LIS3MDL_SPI_WRITE_MASK 0x3F
#define LIS3MDL_SPI_AUTO_INCREMENT_MASK 0x40
#define LIS3MDL_TESLA_PER_LSB ((100.0f / 6842.0f) / 1000000.0f)

static void cs_select(const lis3mdl_sensor_t *sensor)
{
    spi_bus_lock();
    __asm volatile("nop \n nop \n nop");
    gpio_put(sensor->cs_pin, 0);
    __asm volatile("nop \n nop \n nop");
}

static void cs_deselect(const lis3mdl_sensor_t *sensor)
{
    __asm volatile("nop \n nop \n nop");
    gpio_put(sensor->cs_pin, 1);
    __asm volatile("nop \n nop \n nop");
    spi_bus_unlock();
}

bool lis3mdl_sensor_init(lis3mdl_sensor_t *sensor, unsigned int cs_pin)
{
    if (sensor == NULL) {
        return false;
    }

    sensor->cs_pin = cs_pin;

    return lis3mdl_power_up_check(sensor);
}

bool lis3mdl_read_register(const lis3mdl_sensor_t *sensor, uint8_t reg_addr, uint8_t *value)
{
    if (sensor == NULL || value == NULL) {
        return false;
    }

    const uint8_t tx[] = {(uint8_t)(reg_addr | LIS3MDL_SPI_READ_MASK), 0x00};
    uint8_t rx[sizeof(tx)];

    cs_select(sensor);
    int bytes_transferred = spi_write_read_blocking(LIS3MDL_SPI, tx, rx, sizeof(tx));
    cs_deselect(sensor);

    if (bytes_transferred != sizeof(tx)) {
        return false;
    }

    *value = rx[1];
    return true;
}

bool lis3mdl_write_register(const lis3mdl_sensor_t *sensor, uint8_t reg_addr, uint8_t data)
{
    if (sensor == NULL) {
        return false;
    }

    const uint8_t tx[] = {(uint8_t)(reg_addr & LIS3MDL_SPI_WRITE_MASK), data};
    uint8_t rx[sizeof(tx)];

    cs_select(sensor);
    int bytes_transferred = spi_write_read_blocking(LIS3MDL_SPI, tx, rx, sizeof(tx));
    cs_deselect(sensor);

    return bytes_transferred == sizeof(tx);
}

bool lis3mdl_power_up_check(const lis3mdl_sensor_t *sensor)
{
    if (sensor == NULL) {
        return false;
    }

    uint8_t who_am_i;
    if (!lis3mdl_read_register(sensor, LIS3MDL_REG_WHO_AM_I, &who_am_i)) {
        return false;
    }

    return who_am_i == LIS3MDL_WHO_AM_I_VALUE;
}

bool lis3mdl_configure(const lis3mdl_sensor_t *sensor)
{
    if (sensor == NULL) {
        return false;
    }

    const struct {
        uint8_t reg;
        uint8_t value;
    } controls[] = {
        {LIS3MDL_REG_CTRL_REG1, 0xFC},
        {LIS3MDL_REG_CTRL_REG2, 0x00},
        {LIS3MDL_REG_CTRL_REG3, 0x00},
        {LIS3MDL_REG_CTRL_REG4, 0x0C},
        {LIS3MDL_REG_CTRL_REG5, 0x40},
    };

    for (size_t i = 0; i < sizeof(controls) / sizeof(controls[0]); ++i) {
        if (!lis3mdl_write_register(sensor, controls[i].reg, controls[i].value)) {
            return false;
        }
        if (i + 1 < sizeof(controls) / sizeof(controls[0])) {
            sleep_ms(2);
        }
    }

    for (size_t i = 0; i < sizeof(controls) / sizeof(controls[0]); ++i) {
        uint8_t actual;
        if (!lis3mdl_read_register(sensor, controls[i].reg, &actual) ||
            actual != controls[i].value) {
            return false;
        }
    }

    return true;
}

bool lis3mdl_read_data(const lis3mdl_sensor_t *sensor, lis3mdl_data_t *out_data)
{
    if (sensor == NULL || out_data == NULL) {
        return false;
    }

    const uint8_t tx[] = {
        (uint8_t)(LIS3MDL_REG_OUT_X_L | LIS3MDL_SPI_READ_MASK |
                  LIS3MDL_SPI_AUTO_INCREMENT_MASK),
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    uint8_t rx[sizeof(tx)];

    cs_select(sensor);
    int bytes_transferred = spi_write_read_blocking(LIS3MDL_SPI, tx, rx, sizeof(tx));
    cs_deselect(sensor);

    if (bytes_transferred != sizeof(tx)) {
        return false;
    }

    const int16_t raw_x = (int16_t)((uint16_t)rx[2] << 8 | rx[1]);
    const int16_t raw_y = (int16_t)((uint16_t)rx[4] << 8 | rx[3]);
    const int16_t raw_z = (int16_t)((uint16_t)rx[6] << 8 | rx[5]);

    out_data->x = (float)raw_x * LIS3MDL_TESLA_PER_LSB;
    out_data->y = (float)raw_y * LIS3MDL_TESLA_PER_LSB;
    out_data->z = (float)raw_z * LIS3MDL_TESLA_PER_LSB;

    return true;
}

bool lis3mdl_data_ready(const lis3mdl_sensor_t *sensor, bool *ready)
{
    if (sensor == NULL || ready == NULL) {
        return false;
    }

    uint8_t status;
    if (!lis3mdl_read_register(sensor, LIS3MDL_REG_STATUS_REG, &status)) {
        return false;
    }

    *ready = (status & 0x08) != 0;
    return true;
}
