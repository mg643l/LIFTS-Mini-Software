#include "pico/stdlib.h"
#include "tusb.h"

int main(void) {
    if (!tusb_init()) {
        panic("TinyUSB initialization failed");
    }

    absolute_time_t next_print = get_absolute_time();
    while (true) {
        tud_task();

        if (tud_cdc_connected() && time_reached(next_print)) {
            static const char message[] = "Hello, world!\r\n";
            tud_cdc_write(message, sizeof(message) - 1);
            tud_cdc_write_flush();
            next_print = make_timeout_time_ms(1000);
        }

        sleep_ms(1);
    }
}
