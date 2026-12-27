#include "status/status.h"

#include "diskio.h"
#include "usb/usb.h"

#include "ff.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

static char last_error_message[96];
static bool error_occurred;
static bool pending_error_report;

/* Store the latest error and send it immediately when USB is ready. */
void status_report_error(const char *message) {
    snprintf(last_error_message, sizeof(last_error_message), "%s", message);
    error_occurred = true;
    pending_error_report = true;

    if (usb_cdc_connected() &&
        usb_printf("%s\r\n", last_error_message) >= 0) {
        pending_error_report = false;
    }
}

void status_report_fatfs_error(const char *operation, FRESULT result) {
    /* Combine the operation name with the numeric FatFs result. */
    char message[sizeof(last_error_message)];
    snprintf(message, sizeof(message), "%s failed (FatFs error %u)",
             operation, (unsigned int)result);
    status_report_error(message);
}

void status_report_pending(void) {
    /* Retry delivery when a previously unconnected USB host appears. */
    if (pending_error_report && usb_cdc_connected() &&
        usb_printf("%s\r\n", last_error_message) >= 0) {
        pending_error_report = false;
    }
}

void status_print(void) {
    if (usb_cdc_connected()) {
        DWORD free_clusters = 0;
        FATFS *filesystem = NULL;
        FRESULT result = f_getfree("0:", &free_clusters, &filesystem);
        LBA_t sector_count = 0;

        if (result != FR_OK || filesystem == NULL ||
            disk_ioctl(0, GET_SECTOR_COUNT, &sector_count) != RES_OK) {
            usb_printf("%s; Flash usage unavailable\r\n",
                       error_occurred ? last_error_message
                                      : "All systems okay");
            return;
        }

        const uint32_t sector_size = 512u;
        const uint64_t max_bytes = (uint64_t)sector_count * sector_size;
        const uint64_t free_bytes =
            (uint64_t)free_clusters * filesystem->csize * sector_size;
        const uint64_t used_bytes =
            free_bytes < max_bytes
                ? (uint64_t)max_bytes - free_bytes
                : 0u;
        const uint32_t max_kb = (uint32_t)(max_bytes / 1024u);
        const uint32_t used_kb = (uint32_t)((used_bytes + 512u) / 1024u);
        const uint32_t percentage =
            max_kb == 0u ? 0u : (used_kb * 100u) / max_kb;

        usb_printf("%s; Flash %lu KB / %lu KB (%lu%%)\r\n",
                   error_occurred ? last_error_message
                                  : "All systems okay",
                   (unsigned long)used_kb,
                   (unsigned long)max_kb,
                   (unsigned long)percentage);
    }
}

bool status_has_error(void) {
    return error_occurred;
}
