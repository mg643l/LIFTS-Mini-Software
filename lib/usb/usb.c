#include "usb/usb.h"

#include <stdarg.h>
#include <stdio.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "diskio.h"
#include "tusb.h"

#define CDC_PRINTF_BUFFER_SIZE 256
#define CDC_PRINTF_TIMEOUT_MS 500
#define MSC_LOGICAL_UNIT 0
#define MSC_BLOCK_SIZE 512u

/* Selected USB operating mode and a scratch block for MSC transfers. */
static bool selected_mass_storage_mode;
static BYTE msc_block_buffer[MSC_BLOCK_SIZE];

/* Check or initialise the FatFs disk used by USB mass storage. */
static bool msc_disk_ready(void) {
    DSTATUS status = disk_status(MSC_LOGICAL_UNIT);
    if ((status & STA_NOINIT) != 0) {
        status = disk_initialize(MSC_LOGICAL_UNIT);
    }
    return status == 0;
}

bool usb_initialise(bool mass_storage_mode) {
    /* Remember the mode for descriptor selection, then start TinyUSB. */
    selected_mass_storage_mode = mass_storage_mode;
    return tusb_init();
}

bool usb_mass_storage_mode(void) {
    return selected_mass_storage_mode;
}

/* Service USB events; this should be called frequently from the main loop. */
void usb_task(void) {
    tud_task();
}

bool usb_cdc_connected(void) {
    return tud_cdc_connected();
}

int usb_printf(const char *format, ...) {
    char buffer[CDC_PRINTF_BUFFER_SIZE];
    va_list args;
    va_start(args, format);
    int length = vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    if (length < 0 || (size_t)length >= sizeof(buffer)) {
        return -1;
    }
    if (length == 0) {
        return 0;
    }
    if (!tud_cdc_connected()) {
        return -1;
    }

    absolute_time_t deadline = make_timeout_time_ms(CDC_PRINTF_TIMEOUT_MS);
    size_t sent = 0;
    while (sent < (size_t)length) {
        tud_task();
        if (!tud_cdc_connected() || time_reached(deadline)) {
            return -1;
        }

        uint32_t available = tud_cdc_write_available();
        if (available == 0) {
            sleep_ms(1);
            continue;
        }

        size_t remaining = (size_t)length - sent;
        uint32_t chunk = remaining < available ? (uint32_t)remaining : available;
        uint32_t written = tud_cdc_write(buffer + sent, chunk);
        if (written == 0) {
            sleep_ms(1);
            continue;
        }

        sent += written;
        tud_cdc_write_flush();
    }

    return length;
}

void tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8],
                        uint8_t product_id[16], uint8_t product_rev[4]) {
    (void)lun;
    memset(vendor_id, ' ', 8);
    memset(product_id, ' ', 16);
    memset(product_rev, ' ', 4);
    memcpy(vendor_id, "LIFTS", 5);
    memcpy(product_id, "LIFTS Mini Data", 15);
    memcpy(product_rev, "1.0", 3);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    if (lun != MSC_LOGICAL_UNIT || !msc_disk_ready()) {
        tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3a, 0x00);
        return false;
    }
    return true;
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t *block_count,
                         uint16_t *block_size) {
    (void)lun;
    LBA_t sector_count = 0;
    if (msc_disk_ready() &&
        disk_ioctl(MSC_LOGICAL_UNIT, GET_SECTOR_COUNT, &sector_count) ==
            RES_OK) {
        *block_count = (uint32_t)sector_count;
    } else {
        *block_count = 0;
    }
    *block_size = MSC_BLOCK_SIZE;
}

bool tud_msc_is_writable_cb(uint8_t lun) {
    return lun == MSC_LOGICAL_UNIT;
}

int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset,
                          void *buffer, uint32_t bufsize) {
    if (lun != MSC_LOGICAL_UNIT || buffer == NULL ||
        offset > MSC_BLOCK_SIZE || bufsize > MSC_BLOCK_SIZE - offset ||
        !msc_disk_ready()) {
        return -1;
    }
    if (bufsize == 0) {
        return 0;
    }

    BYTE *destination = buffer;
    if (offset == 0 && bufsize == MSC_BLOCK_SIZE) {
        return disk_read(MSC_LOGICAL_UNIT, destination, lba, 1) == RES_OK
                   ? (int32_t)bufsize
                   : -1;
    }
    if (disk_read(MSC_LOGICAL_UNIT, msc_block_buffer, lba, 1) != RES_OK) {
        return -1;
    }
    memcpy(destination, msc_block_buffer + offset, bufsize);
    return (int32_t)bufsize;
}

int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset,
                           uint8_t *buffer, uint32_t bufsize) {
    if (lun != MSC_LOGICAL_UNIT || buffer == NULL ||
        offset > MSC_BLOCK_SIZE || bufsize > MSC_BLOCK_SIZE - offset ||
        !msc_disk_ready()) {
        return -1;
    }
    if (bufsize == 0) {
        return 0;
    }

    if (offset != 0 || bufsize != MSC_BLOCK_SIZE) {
        if (disk_read(MSC_LOGICAL_UNIT, msc_block_buffer, lba, 1) != RES_OK) {
            return -1;
        }
        memcpy(msc_block_buffer + offset, buffer, bufsize);
        buffer = msc_block_buffer;
    }

    if (disk_write(MSC_LOGICAL_UNIT, buffer, lba, 1) != RES_OK) {
        return -1;
    }

    /* TinyUSB sends command status before its write-complete callback. */
    if (disk_ioctl(MSC_LOGICAL_UNIT, CTRL_SYNC, NULL) != RES_OK) {
        return -1;
    }
    return (int32_t)bufsize;
}

int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16],
                        void *buffer, uint16_t bufsize) {
    (void)lun;
    (void)scsi_cmd;
    (void)buffer;
    (void)bufsize;
    return -1;
}
