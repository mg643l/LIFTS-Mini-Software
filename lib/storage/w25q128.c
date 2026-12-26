#include "storage/w25q128.h"

#include <string.h>

#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

/* Flash SPI and command configuration. */
#define FLASH_SPI spi0
#define FLASH_SCK_PIN 22
#define FLASH_MISO_PIN 20
#define FLASH_MOSI_PIN 19
#define FLASH_CS_PIN 17
#define FLASH_SPI_HZ 8000000u

#define FLASH_CMD_READ_ID 0x9F
#define FLASH_CMD_READ_STATUS 0x05
#define FLASH_CMD_WRITE_ENABLE 0x06
#define FLASH_CMD_READ 0x03
#define FLASH_CMD_PAGE_PROGRAM 0x02
#define FLASH_CMD_SECTOR_ERASE 0x20

#define FLASH_STATUS_BUSY 0x01
#define FLASH_STATUS_WEL 0x02
#define FLASH_OPERATION_TIMEOUT_MS 2000

/* Cache whether the SPI peripheral has already been configured. */
static bool spi_configured;

static void flash_select(void) {
    gpio_put(FLASH_CS_PIN, 0);
}

static void flash_deselect(void) {
    gpio_put(FLASH_CS_PIN, 1);
}

/* Perform a SPI write, read, or combined transfer. */
static bool flash_transfer(const uint8_t *tx, uint8_t *rx, size_t length) {
    if (tx != NULL && spi_write_blocking(FLASH_SPI, tx, length) != length) {
        return false;
    }
    if (rx != NULL && spi_read_blocking(FLASH_SPI, 0xFF, rx, length) != length) {
        return false;
    }
    return true;
}

static uint8_t flash_read_status(void) {
    const uint8_t command = FLASH_CMD_READ_STATUS;
    uint8_t status = 0xFF;

    flash_select();
    bool ok = flash_transfer(&command, NULL, 1) &&
              flash_transfer(NULL, &status, 1);
    flash_deselect();

    return ok ? status : 0xFF;
}

/* Wait for the flash busy flag to clear within the operation timeout. */
static bool flash_wait_ready(void) {
    absolute_time_t deadline = make_timeout_time_ms(FLASH_OPERATION_TIMEOUT_MS);
    while (!time_reached(deadline)) {
        if ((flash_read_status() & FLASH_STATUS_BUSY) == 0) {
            return true;
        }
        sleep_ms(1);
    }
    return false;
}

static bool flash_write_enable(void) {
    const uint8_t command = FLASH_CMD_WRITE_ENABLE;
    flash_select();
    bool ok = flash_transfer(&command, NULL, 1);
    flash_deselect();
    uint8_t status = flash_read_status();
    return ok && status != 0xFF && (status & FLASH_STATUS_WEL) != 0;
}

/* Send a command and 24-bit address, leaving the chip selected. */
static bool flash_send_address(uint8_t command, uint32_t address) {
    const uint8_t packet[] = {
        command,
        (uint8_t)(address >> 16),
        (uint8_t)(address >> 8),
        (uint8_t)address
    };
    flash_select();
    return flash_transfer(packet, NULL, sizeof(packet));
}

bool w25q128_read_jedec_id(uint8_t id[3]) {
    if (id == NULL || !spi_configured) {
        return false;
    }

    const uint8_t command = FLASH_CMD_READ_ID;
    flash_select();
    bool ok = flash_transfer(&command, NULL, 1) &&
              flash_transfer(NULL, id, 3);
    flash_deselect();
    return ok;
}

bool w25q128_initialise(void) {
    if (!spi_configured) {
        const uint chip_select_pins[] = {3, 5, 11};
        for (size_t i = 0; i < count_of(chip_select_pins); ++i) {
            gpio_init(chip_select_pins[i]);
            gpio_put(chip_select_pins[i], 1);
            gpio_set_dir(chip_select_pins[i], GPIO_OUT);
        }

        gpio_init(FLASH_CS_PIN);
        gpio_put(FLASH_CS_PIN, 1);
        gpio_set_dir(FLASH_CS_PIN, GPIO_OUT);

        spi_init(FLASH_SPI, FLASH_SPI_HZ);
        spi_set_format(FLASH_SPI, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
        gpio_set_function(FLASH_SCK_PIN, GPIO_FUNC_SPI);
        gpio_set_function(FLASH_MISO_PIN, GPIO_FUNC_SPI);
        gpio_set_function(FLASH_MOSI_PIN, GPIO_FUNC_SPI);
        spi_configured = true;
    }

    uint8_t id[3];
    return w25q128_read_jedec_id(id) &&
           id[0] == 0xEF && id[1] == 0x40 && id[2] == 0x18;
}

/* Enforce address and buffer bounds before issuing a read command. */
bool w25q128_read(uint32_t address, void *buffer, size_t length) {
    if (!spi_configured || (buffer == NULL && length != 0) ||
        address > W25Q128_CAPACITY_BYTES ||
        length > W25Q128_CAPACITY_BYTES - address) {
        return false;
    }
    if (length == 0) {
        return true;
    }

    bool ok = flash_send_address(FLASH_CMD_READ, address) &&
              flash_transfer(NULL, buffer, length);
    flash_deselect();
    return ok;
}

/* Erase and then verify a complete 4 KiB sector. */
bool w25q128_erase_sector(uint32_t address) {
    if (!spi_configured || address >= W25Q128_CAPACITY_BYTES ||
        address % W25Q128_SECTOR_SIZE != 0 ||
        !flash_write_enable()) {
        return false;
    }

    if (!flash_send_address(FLASH_CMD_SECTOR_ERASE, address)) {
        flash_deselect();
        return false;
    }
    flash_deselect();
    if (!flash_wait_ready()) {
        return false;
    }

    uint8_t verify[W25Q128_PAGE_SIZE];
    for (size_t offset = 0; offset < W25Q128_SECTOR_SIZE; offset += sizeof(verify)) {
        if (!w25q128_read(address + (uint32_t)offset, verify, sizeof(verify))) {
            return false;
        }
        for (size_t i = 0; i < sizeof(verify); ++i) {
            if (verify[i] != 0xFF) {
                return false;
            }
        }
    }
    return true;
}

/* Programme and verify at most one 256-byte flash page. */
bool w25q128_program_page(uint32_t address, const uint8_t *data, size_t length) {
    if (!spi_configured || data == NULL || length == 0 ||
        length > W25Q128_PAGE_SIZE ||
        address > W25Q128_CAPACITY_BYTES ||
        length > W25Q128_CAPACITY_BYTES - address ||
        (address % W25Q128_PAGE_SIZE) + length > W25Q128_PAGE_SIZE ||
        !flash_write_enable()) {
        return false;
    }

    bool ok = flash_send_address(FLASH_CMD_PAGE_PROGRAM, address) &&
              flash_transfer(data, NULL, length);
    flash_deselect();
    if (!ok || !flash_wait_ready()) {
        return false;
    }

    uint8_t verify[W25Q128_PAGE_SIZE];
    return w25q128_read(address, verify, length) &&
           memcmp(data, verify, length) == 0;
}
