#include "pico/stdlib.h"
#include "usb/usb.h"

int main(void) {
    if (!usb_init()) {
        panic("TinyUSB initialization failed");
    }

    absolute_time_t next_print = get_absolute_time();
    while (true) {
        usb_task();

        if (usb_cdc_connected() && time_reached(next_print)) {
            usb_printf("Hello, world!\r\n");
            next_print = make_timeout_time_ms(1000);
        }

        sleep_ms(1);
    }
}
