#ifndef BMP585_SENSOR_H
#define BMP585_SENSOR_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float temperature_c;
    float pressure_pa;
} bmp585_data_t;

typedef enum {
    BMP585_OSR_1X = 0x0,
    BMP585_OSR_2X = 0x1,
    BMP585_OSR_4X = 0x2,
    BMP585_OSR_8X = 0x3,
    BMP585_OSR_16X = 0x4,
    BMP585_OSR_32X = 0x5,
    BMP585_OSR_64X = 0x6,
    BMP585_OSR_128X = 0x7
} bmp585_osr_t;

typedef enum {
    BMP585_ODR_240_HZ = 0x00,
    BMP585_ODR_100_HZ = 0x07,
    BMP585_ODR_50_HZ = 0x0A,
    BMP585_ODR_10_HZ = 0x10,
    BMP585_ODR_1_HZ = 0x15
} bmp585_odr_t;

typedef enum {
    BMP585_MODE_STANDBY = 0x00,
    BMP585_MODE_NORMAL = 0x01,
    BMP585_MODE_FORCED = 0x02,
    BMP585_MODE_CONTINUOUS = 0x03
} bmp585_power_mode_t;

typedef enum {
    BMP585_IIR_BYPASS = 0x0,
    BMP585_IIR_COEFF_1 = 0x1,
    BMP585_IIR_COEFF_3 = 0x2,
    BMP585_IIR_COEFF_7 = 0x3,
    BMP585_IIR_COEFF_15 = 0x4,
    BMP585_IIR_COEFF_31 = 0x5,
    BMP585_IIR_COEFF_63 = 0x6,
    BMP585_IIR_COEFF_127 = 0x7
} bmp585_iir_filter_t;

typedef struct {
    unsigned int cs_pin;
} bmp585_sensor_t;

#define BMP585_REG_CHIP_ID 0x01

bool bmp585_sensor_init(bmp585_sensor_t *sensor, unsigned int cs_pin);
bool bmp585_read_register(const bmp585_sensor_t *sensor, uint8_t reg_addr,
                          uint8_t *value);
bool bmp585_write_register(const bmp585_sensor_t *sensor, uint8_t reg_addr,
                           uint8_t data);
bool bmp585_power_up_check(const bmp585_sensor_t *sensor);
bool bmp585_configure(const bmp585_sensor_t *sensor);
bool bmp585_read_data(const bmp585_sensor_t *sensor, bmp585_data_t *out_data);

#endif
