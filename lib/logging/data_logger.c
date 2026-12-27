#include "logging/data_logger.h"

#include "diskio.h"
#include "storage/w25q128.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* FatFs volume settings and log limits. */
#define FAT_VOLUME_LABEL "0:LIFTS MINI"
#define LOG_FILE_COUNT 1000
#define LOG_SYNC_INTERVAL_ROWS 50
#define MAX_USED_CAPACITY_PERCENT 99

static FATFS filesystem;
static FIL log_file;
static bool log_file_open;
static bool log_storage_full;
static uint8_t log_rows_since_sync;

static FRESULT storage_capacity_is_full(bool *is_full) {
    DWORD free_clusters = 0;
    FATFS *mounted_filesystem = NULL;
    FRESULT result = f_getfree("0:", &free_clusters, &mounted_filesystem);
    if (result != FR_OK) {
        return result;
    }

    LBA_t sector_count = 0;
    WORD sector_size = 0;
    if (mounted_filesystem == NULL ||
        disk_ioctl(0, GET_SECTOR_COUNT, &sector_count) != RES_OK ||
        disk_ioctl(0, GET_SECTOR_SIZE, &sector_size) != RES_OK) {
        return FR_DISK_ERR;
    }

    uint64_t total_bytes = (uint64_t)sector_count * sector_size;
    uint64_t free_bytes = (uint64_t)free_clusters *
                          mounted_filesystem->csize * sector_size;
    uint64_t used_bytes = free_bytes < total_bytes
                              ? total_bytes - free_bytes
                              : 0u;
    *is_full = total_bytes == 0u ||
               used_bytes * 100u >=
                   total_bytes * MAX_USED_CAPACITY_PERCENT;
    return FR_OK;
}

static FRESULT stop_if_storage_full(void) {
    bool is_full = false;
    FRESULT result = storage_capacity_is_full(&is_full);
    if (result != FR_OK) {
        return result;
    }
    if (is_full) {
        log_storage_full = true;
        return FR_DENIED;
    }
    return FR_OK;
}

/* Convert an ASCII character to upper case. */
static char uppercase_ascii(char character) {
    if (character >= 'a' && character <= 'z') {
        return (char)(character - 'a' + 'A');
    }
    return character;
}

static bool has_csv_extension(const char *filename) {
    size_t length = strlen(filename);
    return length >= 4 &&
           filename[length - 4] == '.' &&
           uppercase_ascii(filename[length - 3]) == 'C' &&
           uppercase_ascii(filename[length - 2]) == 'S' &&
           uppercase_ascii(filename[length - 1]) == 'V';
}

static void mark_log_number(const char *filename, bool used[LOG_FILE_COUNT]) {
    if (strlen(filename) != 10 ||
        uppercase_ascii(filename[0]) != 'L' ||
        uppercase_ascii(filename[1]) != 'O' ||
        uppercase_ascii(filename[2]) != 'G' ||
        uppercase_ascii(filename[6]) != '.' ||
        uppercase_ascii(filename[7]) != 'C' ||
        uppercase_ascii(filename[8]) != 'S' ||
        uppercase_ascii(filename[9]) != 'V' ||
        filename[3] < '0' || filename[3] > '9' ||
        filename[4] < '0' || filename[4] > '9' ||
        filename[5] < '0' || filename[5] > '9') {
        return;
    }

    unsigned int number = (unsigned int)(filename[3] - '0') * 100u +
                          (unsigned int)(filename[4] - '0') * 10u +
                          (unsigned int)(filename[5] - '0');
    used[number] = true;
}

static FRESULT scan_csv_files(bool used[LOG_FILE_COUNT]) {
    DIR directory;
    FILINFO entry;

    memset(used, 0, sizeof(bool) * LOG_FILE_COUNT);

    FRESULT result = f_opendir(&directory, "0:/");
    if (result != FR_OK) {
        return result;
    }

    while (true) {
        result = f_readdir(&directory, &entry);
        if (result != FR_OK || entry.fname[0] == '\0') {
            break;
        }
        if ((entry.fattrib & AM_DIR) == 0 && has_csv_extension(entry.fname)) {
            mark_log_number(entry.fname, used);
        }
    }

    FRESULT close_result = f_closedir(&directory);
    return result == FR_OK ? close_result : result;
}

static FRESULT create_log_file(void) {
    bool used[LOG_FILE_COUNT];
    FRESULT result = scan_csv_files(used);
    if (result != FR_OK) {
        return result;
    }

    char filename[16];
    for (unsigned int number = 0; number < LOG_FILE_COUNT; ++number) {
        if (used[number]) {
            continue;
        }

        result = stop_if_storage_full();
        if (result != FR_OK) {
            return result;
        }

        snprintf(filename, sizeof(filename), "0:/LOG%03u.csv", number);
        result = f_open(&log_file, filename, FA_WRITE | FA_CREATE_NEW);
        if (result == FR_EXIST) {
            continue;
        }
        if (result != FR_OK) {
            return result;
        }

        log_file_open = true;
        log_rows_since_sync = 0;
        static const char header[] =
            "timestamp_ms,pressure_pa,altitude_m,temperature_c,magnetic_x_ut,"
            "magnetic_y_ut,magnetic_z_ut,imu_temperature_c,gyro_x_dps,"
            "gyro_y_dps,gyro_z_dps,accel_x_g,accel_y_g,accel_z_g\r\n";
        UINT bytes_written = 0;
        result = f_write(&log_file, header, sizeof(header) - 1,
                         &bytes_written);
        if (result == FR_OK && bytes_written != sizeof(header) - 1) {
            result = FR_DISK_ERR;
        }
        if (result == FR_OK) {
            result = f_sync(&log_file);
        }
        if (result != FR_OK) {
            f_close(&log_file);
            log_file_open = false;
            return result;
        }
        return FR_OK;
    }

    return FR_DENIED;
}

FRESULT data_logger_start(void) {
    /* Mount the volume, apply the label, and open the first free log name. */
    log_storage_full = false;
    FRESULT result = f_mount(&filesystem, "0:", 1);
    if (result != FR_OK) {
        return result;
    }
    result = f_setlabel(FAT_VOLUME_LABEL);
    if (result != FR_OK) {
        return result;
    }
    return create_log_file();
}

FRESULT data_logger_write_sensor_row(uint64_t timestamp_ms,
                                     const bmp585_data_t *bmp_data,
                                     const lis3mdl_data_t *lis_data,
                                     const lsm6dso32_data_t *imu_data) {
    if (bmp_data == NULL || lis_data == NULL || imu_data == NULL) {
        return FR_INVALID_PARAMETER;
    }

    if (!log_file_open) {
        return FR_OK;
    }

    FRESULT result = stop_if_storage_full();
    if (result != FR_OK) {
        return result;
    }

    uint32_t pressure_centi = (uint32_t)(bmp_data->pressure_pa * 100.0f);
    int32_t altitude_centi = (int32_t)(
        44330.77f *
        (1.0f - powf(bmp_data->pressure_pa / 101325.0f, 0.190263f)) *
        100.0f);
    uint32_t altitude_magnitude = altitude_centi < 0
        ? (uint32_t)(-(int64_t)altitude_centi)
        : (uint32_t)altitude_centi;
    const char *altitude_sign = altitude_centi < 0 ? "-" : "";
    int32_t temperature_centi =
        (int32_t)(bmp_data->temperature_c * 100.0f);
    uint32_t temperature_magnitude = temperature_centi < 0
        ? (uint32_t)(-(int64_t)temperature_centi)
        : (uint32_t)temperature_centi;
    const char *temperature_sign = temperature_centi < 0 ? "-" : "";

    const float magnetic_values[] = {
        lis_data->x,
        lis_data->y,
        lis_data->z
    };
    char formatted_magnetic_values[sizeof(magnetic_values) / sizeof(magnetic_values[0])][16];
    for (size_t i = 0; i < sizeof(magnetic_values) / sizeof(magnetic_values[0]); ++i) {
        int32_t scaled_value = (int32_t)(magnetic_values[i] * 1000000.0f * 100.0f);
        int64_t magnitude = scaled_value < 0
            ? -(int64_t)scaled_value
            : scaled_value;
        int formatted_length = snprintf(
            formatted_magnetic_values[i], sizeof(formatted_magnetic_values[i]),
            "%s%lu.%02lu", scaled_value < 0 ? "-" : "",
            (unsigned long)(magnitude / 100),
            (unsigned long)(magnitude % 100));
        if (formatted_length < 0 ||
            (size_t)formatted_length >= sizeof(formatted_magnetic_values[i])) {
            return FR_INVALID_PARAMETER;
        }
    }

    const float imu_values[] = {
        imu_data->temp_c,
        imu_data->gx_dps,
        imu_data->gy_dps,
        imu_data->gz_dps,
        imu_data->ax_g,
        imu_data->ay_g,
        imu_data->az_g
    };
    char formatted_imu_values[sizeof(imu_values) / sizeof(imu_values[0])][16];
    for (size_t i = 0; i < sizeof(imu_values) / sizeof(imu_values[0]); ++i) {
        int32_t scaled_value = (int32_t)(imu_values[i] * 100.0f);
        int64_t magnitude = scaled_value < 0
            ? -(int64_t)scaled_value
            : scaled_value;
        int formatted_length = snprintf(
            formatted_imu_values[i], sizeof(formatted_imu_values[i]),
            "%s%lu.%02lu", scaled_value < 0 ? "-" : "",
            (unsigned long)(magnitude / 100),
            (unsigned long)(magnitude % 100));
        if (formatted_length < 0 ||
            (size_t)formatted_length >= sizeof(formatted_imu_values[i])) {
            return FR_INVALID_PARAMETER;
        }
    }

    char row[192];
    int length = snprintf(
        row, sizeof(row),
        "%llu,%lu.%02lu,%s%lu.%02lu,%s%lu.%02lu,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\r\n",
        (unsigned long long)timestamp_ms,
        (unsigned long)(pressure_centi / 100),
        (unsigned long)(pressure_centi % 100),
        altitude_sign,
        (unsigned long)(altitude_magnitude / 100),
        (unsigned long)(altitude_magnitude % 100),
        temperature_sign,
        (unsigned long)(temperature_magnitude / 100),
        (unsigned long)(temperature_magnitude % 100),
        formatted_magnetic_values[0],
        formatted_magnetic_values[1],
        formatted_magnetic_values[2],
        formatted_imu_values[0],
        formatted_imu_values[1],
        formatted_imu_values[2],
        formatted_imu_values[3],
        formatted_imu_values[4],
        formatted_imu_values[5],
        formatted_imu_values[6]);
    if (length < 0 || (size_t)length >= sizeof(row)) {
        return FR_INVALID_PARAMETER;
    }

    UINT bytes_written = 0;
    result = f_write(&log_file, row, (UINT)length, &bytes_written);
    if (result == FR_OK && bytes_written != (UINT)length) {
        result = FR_DISK_ERR;
    }
    if (result == FR_OK) {
        log_rows_since_sync++;
        if (log_rows_since_sync >= LOG_SYNC_INTERVAL_ROWS) {
            result = f_sync(&log_file);
            if (result == FR_OK) {
                log_rows_since_sync = 0;
            }
        }
    }
    if (result == FR_OK) {
        result = stop_if_storage_full();
    }
    return result;
}

FRESULT data_logger_close(void) {
    /* FatFs reports FR_OK when closing an already closed file. */
    if (!log_file_open) {
        return FR_OK;
    }
    FRESULT result = f_close(&log_file);
    log_file_open = false;
    return result;
}

FRESULT data_logger_format(void) {
    /* Allocate a stack buffer for the filesystem formatting operation. */
    static BYTE work_buffer[FF_MAX_SS];
    const MKFS_PARM options = {
        .fmt = FM_FAT | FM_SFD,
        .n_fat = 2,
        .align = W25Q128_SECTOR_SIZE / 512,
        .n_root = 512,
        .au_size = 2048
    };

    FRESULT result = f_mount(&filesystem, "0:", 0);
    if (result != FR_OK) {
        return result;
    }
    result = f_mkfs("0:", &options, work_buffer, sizeof(work_buffer));
    if (result != FR_OK) {
        f_mount(NULL, "0:", 0);
        return result;
    }
    result = f_mount(NULL, "0:", 0);
    if (result != FR_OK) {
        return result;
    }
    result = f_mount(&filesystem, "0:", 1);
    if (result != FR_OK) {
        return result;
    }
    return f_setlabel(FAT_VOLUME_LABEL);
}

bool data_logger_is_open(void) {
    return log_file_open;
}

bool data_logger_is_full(void) {
    return log_storage_full;
}
