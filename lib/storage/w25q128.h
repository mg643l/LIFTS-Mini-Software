#ifndef W25Q128_H
#define W25Q128_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define W25Q128_CAPACITY_BYTES (16u * 1024u * 1024u)
#define W25Q128_SECTOR_SIZE 4096u
#define W25Q128_PAGE_SIZE 256u

/* Set the chip-select pin configured by the application. */
void w25q128_set_cs_pin(unsigned int cs_pin);
/* Initialise the SPI interface and verify that the flash is present. */
bool w25q128_initialise(void);
/* Read the three-byte JEDEC manufacturer identifier. */
bool w25q128_read_jedec_id(uint8_t id[3]);
/* Read bytes from a flash address. */
bool w25q128_read(uint32_t address, void *buffer, size_t length);
/* Erase a complete 4 KiB sector. */
bool w25q128_erase_sector(uint32_t address);
/* Programme one page, without crossing a 256-byte page boundary. */
bool w25q128_program_page(uint32_t address, const uint8_t *data, size_t length);

#endif
