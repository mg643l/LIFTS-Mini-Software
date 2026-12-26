#include "bmp585/BMP585Sensor.h"

#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#define BMP585_SPI spi0
#define BMP585_SPI_READ_BIT 0x80

#define REG_BMP585_REV_ID 0x02
#define REG_BMP585_INT_STATUS 0x27
#define REG_BMP585_STATUS 0x28
#define REG_BMP585_DSP_IIR 0x31
#define REG_BMP585_OSR_CONFIG 0x36
#define REG_BMP585_ODR_CONFIG 0x37
#define REG_BMP585_DATA_START 0x1D

#define BMP585_CHIP_ID_EXPECTED 0x51
#define BMP585_REV_ID_EXPECTED 0x32
#define BMP585_STATUS_NVM_READY_MASK (1u << 1)
#define BMP585_STATUS_NVM_ERROR_MASK (1u << 2)
#define BMP585_INT_STATUS_POR_MASK (1u << 4)

static void cs_select(const bmp585_sensor_t *sensor) {
    __asm volatile("nop \n nop \n nop");
    gpio_put(sensor->cs_pin, 0);
    __asm volatile("nop \n nop \n nop");
}

static void cs_deselect(const bmp585_sensor_t *sensor) {
    __asm volatile("nop \n nop \n nop");
    gpio_put(sensor->cs_pin, 1);
    __asm volatile("nop \n nop \n nop");
}

bool bmp585_read_register(const bmp585_sensor_t *sensor, uint8_t reg_addr,
                          uint8_t *value) {
    if (sensor == NULL || value == NULL) {
        return false;
    }

    const uint8_t tx[2] = {
        (uint8_t)(reg_addr | BMP585_SPI_READ_BIT),
        0x00
    };
    uint8_t rx[2] = {0};

    cs_select(sensor);
    bool ok = spi_write_read_blocking(BMP585_SPI, tx, rx, sizeof(tx)) ==
              sizeof(tx);
    cs_deselect(sensor);

    if (ok) {
        *value = rx[1];
    }
    return ok;
}

bool bmp585_write_register(const bmp585_sensor_t *sensor, uint8_t reg_addr,
                           uint8_t data) {
    if (sensor == NULL) {
        return false;
    }

    const uint8_t tx[2] = {
        (uint8_t)(reg_addr & 0x7F),
        data
    };
    uint8_t rx[2] = {0};

    cs_select(sensor);
    bool ok = spi_write_read_blocking(BMP585_SPI, tx, rx, sizeof(tx)) ==
              sizeof(tx);
    cs_deselect(sensor);
    return ok;
}

bool bmp585_power_up_check(const bmp585_sensor_t *sensor) {
    uint8_t chip_id;
    uint8_t rev_id;
    uint8_t int_status;
    uint8_t status;

    if (!bmp585_read_register(sensor, BMP585_REG_CHIP_ID, &chip_id) ||
        !bmp585_read_register(sensor, REG_BMP585_REV_ID, &rev_id) ||
        !bmp585_read_register(sensor, REG_BMP585_INT_STATUS, &int_status) ||
        !bmp585_read_register(sensor, REG_BMP585_STATUS, &status)) {
        return false;
    }

    bool chip_id_ok = chip_id == BMP585_CHIP_ID_EXPECTED;
    bool rev_id_ok = rev_id == BMP585_REV_ID_EXPECTED;
    bool nvm_ok = (status & BMP585_STATUS_NVM_READY_MASK) != 0 &&
                  (status & BMP585_STATUS_NVM_ERROR_MASK) == 0;
    bool por_ok = (int_status & BMP585_INT_STATUS_POR_MASK) != 0;

    return chip_id_ok && rev_id_ok && nvm_ok && por_ok;
}

bool bmp585_sensor_init(bmp585_sensor_t *sensor, unsigned int cs_pin) {
    if (sensor == NULL) {
        return false;
    }

    sensor->cs_pin = cs_pin;
    gpio_init(sensor->cs_pin);
    gpio_put(sensor->cs_pin, 1);
    gpio_set_dir(sensor->cs_pin, GPIO_OUT);

    const uint8_t dummy_tx[2] = {0x00, 0x00};
    uint8_t dummy_rx[2] = {0};

    cs_select(sensor);
    bool ok = spi_write_read_blocking(BMP585_SPI, dummy_tx, dummy_rx,
                                      sizeof(dummy_tx)) == sizeof(dummy_tx);
    cs_deselect(sensor);

    return ok && bmp585_power_up_check(sensor);
}

bool bmp585_configure(const bmp585_sensor_t *sensor) {
    if (!bmp585_write_register(sensor, REG_BMP585_ODR_CONFIG,
                               BMP585_MODE_STANDBY)) {
        return false;
    }
    sleep_ms(3);

    const uint8_t press_en = 1;
    const uint8_t osr_p = BMP585_OSR_16X;
    const uint8_t osr_t = BMP585_OSR_2X;
    const uint8_t osr_config = (uint8_t)((press_en << 6) |
                                         (osr_p << 3) | osr_t);
    if (!bmp585_write_register(sensor, REG_BMP585_OSR_CONFIG, osr_config)) {
        return false;
    }

    const uint8_t iir_p = BMP585_IIR_COEFF_3;
    const uint8_t iir_t = BMP585_IIR_COEFF_1;
    const uint8_t iir_config = (uint8_t)((iir_p << 3) | iir_t);
    if (!bmp585_write_register(sensor, REG_BMP585_DSP_IIR, iir_config)) {
        return false;
    }

    const uint8_t deep_dis = 1;
    const uint8_t odr = BMP585_ODR_50_HZ;
    const uint8_t odr_config = (uint8_t)((deep_dis << 7) | (odr << 2) |
                                         (BMP585_MODE_NORMAL & 0x03));
    if (!bmp585_write_register(sensor, REG_BMP585_ODR_CONFIG, odr_config)) {
        return false;
    }

    sleep_ms(5);
    return true;
}

bool bmp585_read_data(const bmp585_sensor_t *sensor, bmp585_data_t *out_data) {
    if (sensor == NULL || out_data == NULL) {
        return false;
    }

    uint8_t tx[7] = {
        (uint8_t)(REG_BMP585_DATA_START | BMP585_SPI_READ_BIT),
        0, 0, 0, 0, 0, 0
    };
    uint8_t rx[7] = {0};

    cs_select(sensor);
    bool ok = spi_write_read_blocking(BMP585_SPI, tx, rx, sizeof(tx)) ==
              sizeof(tx);
    cs_deselect(sensor);
    if (!ok) {
        return false;
    }

    uint32_t raw_temp = ((uint32_t)rx[3] << 16) |
                        ((uint32_t)rx[2] << 8) | rx[1];
    uint32_t raw_press = ((uint32_t)rx[6] << 16) |
                         ((uint32_t)rx[5] << 8) | rx[4];

    int32_t signed_temp = (int32_t)raw_temp;
    if ((signed_temp & 0x00800000) != 0) {
        signed_temp |= (int32_t)0xFF000000;
    }

    out_data->temperature_c = (float)signed_temp / 65536.0f;
    out_data->pressure_pa = (float)raw_press / 64.0f;
    return true;
}
