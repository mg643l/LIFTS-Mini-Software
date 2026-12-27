#ifndef DATA_LOGGER_H
#define DATA_LOGGER_H

#include "bmp585/BMP585Sensor.h"
#include "lis3mdl/LIS3MDLSensor.h"
#include "lsm6dso32/LSM6DSO32Sensor.h"
#include "ff.h"

#include <stdbool.h>
#include <stdint.h>

/* Mount the filesystem and create a new log file. */
FRESULT data_logger_start(void);
/* Append one timestamped row for all sensors when the log has room. */
FRESULT data_logger_write_sensor_row(uint64_t timestamp_ms,
                                     const bmp585_data_t *bmp_data,
                                     const lis3mdl_data_t *lis_data,
                                     const lsm6dso32_data_t *imu_data);
/* Flush and close the active log file. */
FRESULT data_logger_close(void);
/* Format the flash volume and restore its volume label. */
FRESULT data_logger_format(void);
/* Return whether a log file is currently open. */
bool data_logger_is_open(void);
/* Return whether the flash volume has reached the logging capacity limit. */
bool data_logger_is_full(void);

#endif
