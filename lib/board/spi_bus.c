#include "board/spi_bus.h"

#include "pico/mutex.h"

static mutex_t spi_bus_mutex;

void spi_bus_init(void) {
    mutex_init(&spi_bus_mutex);
}

void spi_bus_lock(void) {
    mutex_enter_blocking(&spi_bus_mutex);
}

void spi_bus_unlock(void) {
    mutex_exit(&spi_bus_mutex);
}
