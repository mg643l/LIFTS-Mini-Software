#ifndef LIS3MDL_SENSOR_H
#define LIS3MDL_SENSOR_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    unsigned int cs_pin;
} lis3mdl_sensor_t;

typedef struct {
    float x; /* Magnetic field on the X axis in tesla */
    float y; /* Magnetic field on the Y axis in tesla */
    float z; /* Magnetic field on the Z axis in tesla */
} lis3mdl_data_t;

#define LIS3MDL_REG_WHO_AM_I 0x0F

bool lis3mdl_sensor_init(lis3mdl_sensor_t *sensor, unsigned int cs_pin);
bool lis3mdl_read_register(const lis3mdl_sensor_t *sensor, uint8_t reg_addr, uint8_t *value);
bool lis3mdl_write_register(const lis3mdl_sensor_t *sensor, uint8_t reg_addr, uint8_t data);
bool lis3mdl_power_up_check(const lis3mdl_sensor_t *sensor);
bool lis3mdl_configure(const lis3mdl_sensor_t *sensor);
bool lis3mdl_read_data(const lis3mdl_sensor_t *sensor, lis3mdl_data_t *out_data);
bool lis3mdl_data_ready(const lis3mdl_sensor_t *sensor, bool *ready);

#endif
