#include "usb/usb.h"

#include <stdarg.h>
#include <stdio.h>

#include "pico/stdlib.h"
#include "tusb.h"

#define CDC_PRINTF_BUFFER_SIZE 256
#define CDC_PRINTF_TIMEOUT_MS 500

bool usb_init(void) {
    return tusb_init();
}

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
