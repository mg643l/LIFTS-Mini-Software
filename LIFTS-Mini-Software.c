#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "usb/usb.h"

#define FLASH_SPI spi0
#define FLASH_SCK_PIN 22
#define FLASH_MISO_PIN 20
#define FLASH_MOSI_PIN 19
#define FLASH_CS_PIN 17
#define FLASH_READ_JEDEC_ID 0x9F

static void flash_read_jedec_id(uint8_t id[3]) {
    const uint8_t command = FLASH_READ_JEDEC_ID;

    gpio_put(FLASH_CS_PIN, 0);
    spi_write_blocking(FLASH_SPI, &command, 1);
    spi_read_blocking(FLASH_SPI, 0xFF, id, 3);
    gpio_put(FLASH_CS_PIN, 1);
}

int main(void) {
    if (!usb_init()) {
        panic("TinyUSB initialization failed");
    }

    const uint other_chip_select_pins[] = {3, 5, 11};
    for (size_t i = 0; i < count_of(other_chip_select_pins); ++i) {
        gpio_init(other_chip_select_pins[i]);
        gpio_put(other_chip_select_pins[i], 1);
        gpio_set_dir(other_chip_select_pins[i], GPIO_OUT);
    }

    gpio_init(FLASH_CS_PIN);
    gpio_put(FLASH_CS_PIN, 1);
    gpio_set_dir(FLASH_CS_PIN, GPIO_OUT);

    spi_init(FLASH_SPI, 500 * 1000);
    spi_set_format(FLASH_SPI, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    gpio_set_function(FLASH_SCK_PIN, GPIO_FUNC_SPI);
    gpio_set_function(FLASH_MISO_PIN, GPIO_FUNC_SPI);
    gpio_set_function(FLASH_MOSI_PIN, GPIO_FUNC_SPI);

    absolute_time_t next_read = get_absolute_time();
    while (true) {
        usb_task();

        if (time_reached(next_read)) {
            uint8_t id[3];
            flash_read_jedec_id(id);

            if (usb_cdc_connected()) {
                const char *match =
                    id[0] == 0xEF && id[1] == 0x40 && id[2] == 0x18
                        ? " (W25Q128JV)"
                        : " (unexpected ID)";
                usb_printf("JEDEC ID: %02X %02X %02X%s\r\n",
                           id[0], id[1], id[2], match);
            }

            next_read = make_timeout_time_ms(1000);
        }

        sleep_ms(1);
    }
}
