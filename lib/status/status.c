#include "status/status.h"

#include "usb/usb.h"

#include <stdbool.h>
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
        usb_printf("%s\r\n", error_occurred
                                 ? last_error_message
                                 : "All systems okay");
    }
}

bool status_has_error(void) {
    return error_occurred;
}
