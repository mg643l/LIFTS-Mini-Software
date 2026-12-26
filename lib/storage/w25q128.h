#ifndef W25Q128_H
#define W25Q128_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define W25Q128_CAPACITY_BYTES (16u * 1024u * 1024u)
#define W25Q128_SECTOR_SIZE 4096u
#define W25Q128_PAGE_SIZE 256u

bool w25q128_init(void);
bool w25q128_read_jedec_id(uint8_t id[3]);
bool w25q128_read(uint32_t address, void *buffer, size_t length);
bool w25q128_erase_sector(uint32_t address);
bool w25q128_program_page(uint32_t address, const uint8_t *data, size_t length);

#endif
