#ifndef LSM6DSO32_SENSOR_H
#define LSM6DSO32_SENSOR_H

#include <stdbool.h>
#include <stdint.h>

#define LSM6DSO32_REG_WHO_AM_I 0x0F

typedef struct {
    float temp_c;
    float gx_dps;
    float gy_dps;
    float gz_dps;
    float ax_g;
    float ay_g;
    float az_g;
} lsm6dso32_data_t;

typedef enum {
    LSM6DSO32_ODR_POWER_DOWN = 0x0,
    LSM6DSO32_ODR_12_5_HZ = 0x1,
    LSM6DSO32_ODR_26_HZ = 0x2,
    LSM6DSO32_ODR_52_HZ = 0x3,
    LSM6DSO32_ODR_104_HZ = 0x4,
    LSM6DSO32_ODR_208_HZ = 0x5,
    LSM6DSO32_ODR_416_HZ = 0x6,
    LSM6DSO32_ODR_833_HZ = 0x7,
    LSM6DSO32_ODR_1_66_KHZ = 0x8,
    LSM6DSO32_ODR_3_33_KHZ = 0x9,
    LSM6DSO32_ODR_6_66_KHZ = 0xA
} lsm6dso32_odr_t;

typedef enum {
    LSM6DSO32_XL_FS_4G = 0x0,
    LSM6DSO32_XL_FS_32G = 0x1,
    LSM6DSO32_XL_FS_8G = 0x2,
    LSM6DSO32_XL_FS_16G = 0x3
} lsm6dso32_xl_fs_t;

typedef enum {
    LSM6DSO32_G_FS_250_DPS = 0x0,
    LSM6DSO32_G_FS_500_DPS = 0x1,
    LSM6DSO32_G_FS_1000_DPS = 0x2,
    LSM6DSO32_G_FS_2000_DPS = 0x3
} lsm6dso32_g_fs_t;

typedef struct {
    unsigned int cs_pin;
} lsm6dso32_sensor_t;

bool lsm6dso32_sensor_init(lsm6dso32_sensor_t *sensor, unsigned int cs_pin);
bool lsm6dso32_read_register(const lsm6dso32_sensor_t *sensor, uint8_t reg_addr, uint8_t *value);
bool lsm6dso32_write_register(const lsm6dso32_sensor_t *sensor, uint8_t reg_addr, uint8_t data);
bool lsm6dso32_power_up_check(const lsm6dso32_sensor_t *sensor);
bool lsm6dso32_configure(const lsm6dso32_sensor_t *sensor);
bool lsm6dso32_read_data(const lsm6dso32_sensor_t *sensor, lsm6dso32_data_t *out_data);

#endif
