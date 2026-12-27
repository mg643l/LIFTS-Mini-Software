#include "lsm6dso32/LSM6DSO32Sensor.h"
#include "board/spi_bus.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#include <stddef.h>

#define LSM6DSO32_SPI spi0
#define LSM6DSO32_SPI_READ_BIT 0x80

#define REG_LSM6DSO32_CTRL1_XL 0x10
#define REG_LSM6DSO32_CTRL2_G 0x11
#define REG_LSM6DSO32_CTRL3_C 0x12
#define REG_LSM6DSO32_CTRL4_C 0x13
#define REG_LSM6DSO32_CTRL9_XL 0x18
#define REG_LSM6DSO32_STATUS_REG 0x1E
#define REG_LSM6DSO32_DATA_START 0x20

#define LSM6DSO32_WHO_AM_I_EXPECTED 0x6C
#define LSM6DSO32_RESET_TIMEOUT_MS 100

static void cs_select(const lsm6dso32_sensor_t *sensor)
{
    spi_bus_lock();
    __asm volatile("nop \n nop \n nop");
    gpio_put(sensor->cs_pin, 0);
    __asm volatile("nop \n nop \n nop");
}

static void cs_deselect(const lsm6dso32_sensor_t *sensor)
{
    __asm volatile("nop \n nop \n nop");
    gpio_put(sensor->cs_pin, 1);
    __asm volatile("nop \n nop \n nop");
    spi_bus_unlock();
}

bool lsm6dso32_sensor_init(lsm6dso32_sensor_t *sensor, unsigned int cs_pin)
{
    if (sensor == NULL) {
        return false;
    }

    sensor->cs_pin = cs_pin;
    gpio_init(sensor->cs_pin);
    gpio_put(sensor->cs_pin, 1);
    gpio_set_dir(sensor->cs_pin, GPIO_OUT);

    const uint8_t tx[2] = {0x00, 0x00};
    uint8_t rx[2];

    cs_select(sensor);
    const bool ok = spi_write_read_blocking(LSM6DSO32_SPI, tx, rx, sizeof(tx)) == sizeof(tx);
    cs_deselect(sensor);
    return ok && lsm6dso32_power_up_check(sensor);
}

bool lsm6dso32_read_register(const lsm6dso32_sensor_t *sensor, uint8_t reg_addr, uint8_t *value)
{
    if (sensor == NULL || value == NULL) {
        return false;
    }

    const uint8_t tx[2] = {reg_addr | LSM6DSO32_SPI_READ_BIT, 0x00};
    uint8_t rx[2];

    cs_select(sensor);
    const bool ok = spi_write_read_blocking(LSM6DSO32_SPI, tx, rx, sizeof(tx)) == sizeof(tx);
    cs_deselect(sensor);
    if (!ok) {
        return false;
    }

    *value = rx[1];
    return true;
}

bool lsm6dso32_write_register(const lsm6dso32_sensor_t *sensor, uint8_t reg_addr, uint8_t data)
{
    if (sensor == NULL) {
        return false;
    }

    const uint8_t tx[2] = {reg_addr & 0x7F, data};
    uint8_t rx[2];

    cs_select(sensor);
    const bool ok = spi_write_read_blocking(LSM6DSO32_SPI, tx, rx, sizeof(tx)) == sizeof(tx);
    cs_deselect(sensor);
    return ok;
}

bool lsm6dso32_power_up_check(const lsm6dso32_sensor_t *sensor)
{
    if (sensor == NULL) {
        return false;
    }

    uint8_t who_am_i = 0;
    return lsm6dso32_read_register(sensor, LSM6DSO32_REG_WHO_AM_I, &who_am_i) &&
           who_am_i == LSM6DSO32_WHO_AM_I_EXPECTED;
}

bool lsm6dso32_configure(const lsm6dso32_sensor_t *sensor)
{
    if (sensor == NULL ||
        !lsm6dso32_write_register(sensor, REG_LSM6DSO32_CTRL3_C, 0x01)) {
        return false;
    }

    bool reset_complete = false;
    for (uint32_t elapsed_ms = 0; elapsed_ms < LSM6DSO32_RESET_TIMEOUT_MS; ++elapsed_ms) {
        sleep_ms(1);
        uint8_t ctrl3_c = 0;
        if (!lsm6dso32_read_register(sensor, REG_LSM6DSO32_CTRL3_C, &ctrl3_c)) {
            return false;
        }
        if ((ctrl3_c & 0x01) == 0) {
            reset_complete = true;
            break;
        }
    }
    if (!reset_complete) {
        return false;
    }

    const uint8_t xl_config = (uint8_t)((LSM6DSO32_ODR_104_HZ << 4) |
                                         (LSM6DSO32_XL_FS_8G << 2));
    const uint8_t g_config = (uint8_t)((LSM6DSO32_ODR_104_HZ << 4) |
                                        (LSM6DSO32_G_FS_2000_DPS << 2));
    if (!lsm6dso32_write_register(sensor, REG_LSM6DSO32_CTRL4_C, 0x04) ||
        !lsm6dso32_write_register(sensor, REG_LSM6DSO32_CTRL9_XL, 0xE2) ||
        !lsm6dso32_write_register(sensor, REG_LSM6DSO32_CTRL3_C, 0x44) ||
        !lsm6dso32_write_register(sensor, REG_LSM6DSO32_CTRL1_XL, xl_config) ||
        !lsm6dso32_write_register(sensor, REG_LSM6DSO32_CTRL2_G, g_config)) {
        return false;
    }

    sleep_ms(5);
    return true;
}

bool lsm6dso32_read_data(const lsm6dso32_sensor_t *sensor, lsm6dso32_data_t *out_data)
{
    if (sensor == NULL || out_data == NULL) {
        return false;
    }

    const uint8_t tx[15] = {REG_LSM6DSO32_DATA_START | LSM6DSO32_SPI_READ_BIT};
    uint8_t rx[15];

    cs_select(sensor);
    const bool ok = spi_write_read_blocking(LSM6DSO32_SPI, tx, rx, sizeof(tx)) == sizeof(tx);
    cs_deselect(sensor);
    if (!ok) {
        return false;
    }

    const int16_t raw_temp = (int16_t)((uint16_t)rx[2] << 8 | rx[1]);
    const int16_t raw_gx = (int16_t)((uint16_t)rx[4] << 8 | rx[3]);
    const int16_t raw_gy = (int16_t)((uint16_t)rx[6] << 8 | rx[5]);
    const int16_t raw_gz = (int16_t)((uint16_t)rx[8] << 8 | rx[7]);
    const int16_t raw_ax = (int16_t)((uint16_t)rx[10] << 8 | rx[9]);
    const int16_t raw_ay = (int16_t)((uint16_t)rx[12] << 8 | rx[11]);
    const int16_t raw_az = (int16_t)((uint16_t)rx[14] << 8 | rx[13]);

    out_data->temp_c = 25.0f + ((float)raw_temp / 256.0f);
    out_data->gx_dps = (float)raw_gx * (70.0f / 1000.0f);
    out_data->gy_dps = (float)raw_gy * (70.0f / 1000.0f);
    out_data->gz_dps = (float)raw_gz * (70.0f / 1000.0f);
    out_data->ax_g = (float)raw_ax * (0.244f / 1000.0f);
    out_data->ay_g = (float)raw_ay * (0.244f / 1000.0f);
    out_data->az_g = (float)raw_az * (0.244f / 1000.0f);
    return true;
}
