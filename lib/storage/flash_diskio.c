#include "ff.h"
#include "diskio.h"
#include "storage/w25q128.h"

#include <string.h>

#define FLASH_DISK_NUMBER 0
#define FLASH_LOGICAL_SECTOR_SIZE 512u
#define FLASH_LOGICAL_SECTOR_COUNT (W25Q128_CAPACITY_BYTES / FLASH_LOGICAL_SECTOR_SIZE)
#define FLASH_ERASE_BLOCK_SECTORS (W25Q128_SECTOR_SIZE / FLASH_LOGICAL_SECTOR_SIZE)

static bool disk_ready;
static uint8_t erase_block_buffer[W25Q128_SECTOR_SIZE];
static bool erase_block_cache_valid;
static bool erase_block_cache_dirty;
static LBA_t erase_block_cache_start;

static DRESULT flush_erase_block_cache(void) {
    if (!erase_block_cache_valid || !erase_block_cache_dirty) {
        return RES_OK;
    }

    uint32_t address = erase_block_cache_start * FLASH_LOGICAL_SECTOR_SIZE;
    if (!w25q128_erase_sector(address)) {
        return RES_ERROR;
    }
    for (size_t offset = 0; offset < sizeof(erase_block_buffer);
         offset += W25Q128_PAGE_SIZE) {
        if (!w25q128_program_page(address + (uint32_t)offset,
                                  erase_block_buffer + offset,
                                  W25Q128_PAGE_SIZE)) {
            return RES_ERROR;
        }
    }

    erase_block_cache_dirty = false;
    return RES_OK;
}

static DRESULT load_erase_block_cache(LBA_t block_start) {
    if (erase_block_cache_valid && erase_block_cache_start == block_start) {
        return RES_OK;
    }
    if (flush_erase_block_cache() != RES_OK) {
        return RES_ERROR;
    }

    uint32_t address = block_start * FLASH_LOGICAL_SECTOR_SIZE;
    if (!w25q128_read(address, erase_block_buffer,
                      sizeof(erase_block_buffer))) {
        return RES_ERROR;
    }
    erase_block_cache_start = block_start;
    erase_block_cache_valid = true;
    erase_block_cache_dirty = false;
    return RES_OK;
}

/* Initialise the flash when requested by the FatFs disk layer. */
DSTATUS disk_initialize(BYTE pdrv) {
    if (pdrv != FLASH_DISK_NUMBER) {
        return STA_NOINIT;
    }

    disk_ready = w25q128_initialise();
    return disk_ready ? 0 : STA_NOINIT;
}

DSTATUS disk_status(BYTE pdrv) {
    if (pdrv != FLASH_DISK_NUMBER || !disk_ready) {
        return STA_NOINIT;
    }
    return 0;
}

/* Translate 512-byte logical sectors into flash read addresses. */
DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count) {
    if (pdrv != FLASH_DISK_NUMBER || buff == NULL || count == 0) {
        return RES_PARERR;
    }
    if (!disk_ready) {
        return RES_NOTRDY;
    }
    if (sector >= FLASH_LOGICAL_SECTOR_COUNT ||
        count > FLASH_LOGICAL_SECTOR_COUNT - sector) {
        return RES_PARERR;
    }

    while (count > 0) {
        if (erase_block_cache_valid &&
            sector >= erase_block_cache_start &&
            sector < erase_block_cache_start + FLASH_ERASE_BLOCK_SECTORS) {
            UINT offset_sectors = (UINT)(sector - erase_block_cache_start);
            UINT block_count = FLASH_ERASE_BLOCK_SECTORS - offset_sectors;
            if (block_count > count) {
                block_count = count;
            }
            memcpy(buff,
                   erase_block_buffer +
                       offset_sectors * FLASH_LOGICAL_SECTOR_SIZE,
                   (size_t)block_count * FLASH_LOGICAL_SECTOR_SIZE);
            sector += block_count;
            count -= block_count;
            buff += (size_t)block_count * FLASH_LOGICAL_SECTOR_SIZE;
            continue;
        }

        UINT read_count = count;
        if (erase_block_cache_valid &&
            sector < erase_block_cache_start &&
            sector + read_count > erase_block_cache_start) {
            read_count = (UINT)(erase_block_cache_start - sector);
        }
        uint32_t address = sector * FLASH_LOGICAL_SECTOR_SIZE;
        size_t length = (size_t)read_count * FLASH_LOGICAL_SECTOR_SIZE;
        if (!w25q128_read(address, buff, length)) {
            return RES_ERROR;
        }
        sector += read_count;
        count -= read_count;
        buff += length;
    }
    return RES_OK;
}

/* Rewrite complete 4 KiB flash sectors to preserve unwritten data. */
DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count) {
    if (pdrv != FLASH_DISK_NUMBER || buff == NULL || count == 0) {
        return RES_PARERR;
    }
    if (!disk_ready) {
        return RES_NOTRDY;
    }
    if (sector >= FLASH_LOGICAL_SECTOR_COUNT ||
        count > FLASH_LOGICAL_SECTOR_COUNT - sector) {
        return RES_PARERR;
    }

    while (count > 0) {
        LBA_t block_start = sector - (sector % FLASH_ERASE_BLOCK_SECTORS);
        if (load_erase_block_cache(block_start) != RES_OK) {
            return RES_ERROR;
        }
        UINT offset_sectors = (UINT)(sector - block_start);
        UINT block_count = FLASH_ERASE_BLOCK_SECTORS - offset_sectors;
        if (block_count > count) {
            block_count = count;
        }

        memcpy(erase_block_buffer + offset_sectors * FLASH_LOGICAL_SECTOR_SIZE,
               buff, (size_t)block_count * FLASH_LOGICAL_SECTOR_SIZE);
        erase_block_cache_dirty = true;

        sector += block_count;
        count -= block_count;
        buff += (size_t)block_count * FLASH_LOGICAL_SECTOR_SIZE;
    }

    return RES_OK;
}

/* Return FatFs geometry and synchronisation information. */
DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff) {
    if (pdrv != FLASH_DISK_NUMBER) {
        return RES_PARERR;
    }
    if (!disk_ready) {
        return RES_NOTRDY;
    }

    switch (cmd) {
        case CTRL_SYNC:
            return flush_erase_block_cache();
        case GET_SECTOR_COUNT:
            if (buff == NULL) {
                return RES_PARERR;
            }
            *(LBA_t *)buff = FLASH_LOGICAL_SECTOR_COUNT;
            return RES_OK;
        case GET_SECTOR_SIZE:
            if (buff == NULL) {
                return RES_PARERR;
            }
            *(WORD *)buff = FLASH_LOGICAL_SECTOR_SIZE;
            return RES_OK;
        case GET_BLOCK_SIZE:
            if (buff == NULL) {
                return RES_PARERR;
            }
            *(DWORD *)buff = FLASH_ERASE_BLOCK_SECTORS;
            return RES_OK;
        default:
            return RES_PARERR;
    }
}
