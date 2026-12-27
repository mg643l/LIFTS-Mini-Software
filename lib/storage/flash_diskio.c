#include "ff.h"
#include "diskio.h"
#include "storage/w25q128.h"

#include <string.h>

#define FLASH_DISK_NUMBER 0
#define FLASH_LOGICAL_SECTOR_SIZE 512u
#define FLASH_PHYSICAL_BLOCK_COUNT \
    (W25Q128_CAPACITY_BYTES / W25Q128_SECTOR_SIZE)
#define FLASH_SNAPSHOT_SLOT_COUNT 3u
#define FLASH_SNAPSHOT_BLOCK_COUNT 3u
#define FLASH_JOURNAL_BLOCK_COUNT 17u
#define FLASH_METADATA_BLOCK_COUNT \
    (FLASH_SNAPSHOT_SLOT_COUNT * FLASH_SNAPSHOT_BLOCK_COUNT + \
     FLASH_JOURNAL_BLOCK_COUNT)
#define FLASH_DATA_BLOCK_COUNT \
    (FLASH_PHYSICAL_BLOCK_COUNT - FLASH_METADATA_BLOCK_COUNT)
#define FLASH_SPARE_BLOCK_COUNT 64u
#define FLASH_LOGICAL_BLOCK_COUNT \
    (FLASH_DATA_BLOCK_COUNT - FLASH_SPARE_BLOCK_COUNT)
#define FLASH_LOGICAL_SECTOR_COUNT \
    (FLASH_LOGICAL_BLOCK_COUNT * W25Q128_SECTOR_SIZE / \
     FLASH_LOGICAL_SECTOR_SIZE)
#define FLASH_ERASE_BLOCK_SECTORS \
    (W25Q128_SECTOR_SIZE / FLASH_LOGICAL_SECTOR_SIZE)

#define SNAPSHOT_MAGIC 0x31464C57u
#define SNAPSHOT_VERSION 1u
#define SNAPSHOT_COMMIT 0xC04D17EDu
#define SNAPSHOT_MAP_BYTES (FLASH_LOGICAL_BLOCK_COUNT * sizeof(uint16_t))
#define SNAPSHOT_HEADER_OFFSET \
    (FLASH_SNAPSHOT_BLOCK_COUNT * W25Q128_SECTOR_SIZE - W25Q128_PAGE_SIZE)
#define JOURNAL_RECORD_SIZE 16u
#define JOURNAL_RECORDS_PER_BLOCK \
    (W25Q128_SECTOR_SIZE / JOURNAL_RECORD_SIZE)
#define JOURNAL_RECORD_COUNT \
    (FLASH_JOURNAL_BLOCK_COUNT * JOURNAL_RECORDS_PER_BLOCK)

static bool disk_ready;
static uint8_t erase_block_buffer[W25Q128_SECTOR_SIZE];
static bool erase_block_cache_valid;
static bool erase_block_cache_dirty;
static LBA_t erase_block_cache_start;

static uint16_t logical_to_physical[FLASH_LOGICAL_BLOCK_COUNT];
static uint16_t candidate_mapping[FLASH_LOGICAL_BLOCK_COUNT];
static bool physical_block_used[FLASH_DATA_BLOCK_COUNT];
static bool candidate_block_used[FLASH_DATA_BLOCK_COUNT];
static uint8_t mapping_snapshot_buffer[SNAPSHOT_MAP_BYTES];
static uint32_t active_snapshot_slot;
static uint32_t allocation_cursor;
static uint32_t next_journal_record;
static uint64_t snapshot_generation;
static uint64_t mapping_sequence;

typedef enum {
    FTL_LOAD_OK,
    FTL_LOAD_EMPTY,
    FTL_LOAD_ERROR
} ftl_load_result_t;

static uint32_t read_u32_le(const uint8_t *buffer) {
    return (uint32_t)buffer[0] |
           (uint32_t)buffer[1] << 8 |
           (uint32_t)buffer[2] << 16 |
           (uint32_t)buffer[3] << 24;
}

static uint64_t read_u64_le(const uint8_t *buffer) {
    return (uint64_t)read_u32_le(buffer) |
           (uint64_t)read_u32_le(buffer + 4) << 32;
}

static void write_u16_le(uint8_t *buffer, uint16_t value) {
    buffer[0] = (uint8_t)value;
    buffer[1] = (uint8_t)(value >> 8);
}

static void write_u32_le(uint8_t *buffer, uint32_t value) {
    buffer[0] = (uint8_t)value;
    buffer[1] = (uint8_t)(value >> 8);
    buffer[2] = (uint8_t)(value >> 16);
    buffer[3] = (uint8_t)(value >> 24);
}

static void write_u64_le(uint8_t *buffer, uint64_t value) {
    write_u32_le(buffer, (uint32_t)value);
    write_u32_le(buffer + 4, (uint32_t)(value >> 32));
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data,
                             size_t length) {
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (unsigned int bit = 0; bit < 8; ++bit) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return crc;
}

static uint32_t crc32(const uint8_t *data, size_t length) {
    return crc32_update(0xFFFFFFFFu, data, length) ^ 0xFFFFFFFFu;
}

static uint32_t physical_block_address(uint32_t block) {
    return block * W25Q128_SECTOR_SIZE;
}

static uint32_t snapshot_block(uint32_t slot) {
    return FLASH_DATA_BLOCK_COUNT + slot * FLASH_SNAPSHOT_BLOCK_COUNT;
}

static uint32_t journal_block(uint32_t index) {
    return FLASH_DATA_BLOCK_COUNT +
           FLASH_SNAPSHOT_SLOT_COUNT * FLASH_SNAPSHOT_BLOCK_COUNT + index;
}

static uint32_t snapshot_address(uint32_t slot) {
    return physical_block_address(snapshot_block(slot));
}

static uint32_t journal_record_address(uint32_t index) {
    uint32_t block = journal_block(index / JOURNAL_RECORDS_PER_BLOCK);
    uint32_t offset =
        (index % JOURNAL_RECORDS_PER_BLOCK) * JOURNAL_RECORD_SIZE;
    return physical_block_address(block) + offset;
}

static bool erase_physical_block(uint32_t block) {
    return w25q128_erase_sector(physical_block_address(block));
}

static bool erase_journal(void) {
    for (uint32_t i = 0; i < FLASH_JOURNAL_BLOCK_COUNT; ++i) {
        if (!erase_physical_block(journal_block(i))) {
            return false;
        }
    }
    next_journal_record = 0;
    return true;
}

static bool read_snapshot(uint32_t slot, uint64_t *generation,
                          uint64_t *sequence, uint32_t *saved_cursor) {
    uint8_t header[W25Q128_PAGE_SIZE];
    uint32_t header_address =
        snapshot_address(slot) + SNAPSHOT_HEADER_OFFSET;
    if (!w25q128_read(header_address, header, sizeof(header))) {
        return false;
    }

    if (read_u32_le(header) != SNAPSHOT_MAGIC ||
        read_u32_le(header + 4) != SNAPSHOT_VERSION ||
        read_u32_le(header + 24) != FLASH_LOGICAL_BLOCK_COUNT ||
        read_u32_le(header + 36) != crc32(header, 36) ||
        read_u32_le(header + 40) != SNAPSHOT_COMMIT) {
        return false;
    }

    uint64_t candidate_generation = read_u64_le(header + 8);
    uint64_t candidate_sequence = read_u64_le(header + 16);
    uint32_t candidate_cursor = read_u32_le(header + 32);
    if (candidate_cursor >= FLASH_DATA_BLOCK_COUNT ||
        !w25q128_read(snapshot_address(slot), mapping_snapshot_buffer,
                      sizeof(mapping_snapshot_buffer)) ||
        crc32(mapping_snapshot_buffer, sizeof(mapping_snapshot_buffer)) !=
            read_u32_le(header + 28)) {
        return false;
    }

    memset(candidate_block_used, 0, sizeof(candidate_block_used));
    for (uint32_t i = 0; i < FLASH_LOGICAL_BLOCK_COUNT; ++i) {
        uint16_t physical =
            (uint16_t)mapping_snapshot_buffer[i * 2] |
            (uint16_t)mapping_snapshot_buffer[i * 2 + 1] << 8;
        if (physical != UINT16_MAX) {
            if (physical >= FLASH_DATA_BLOCK_COUNT ||
                candidate_block_used[physical]) {
                return false;
            }
            candidate_block_used[physical] = true;
        }
        candidate_mapping[i] = physical;
    }

    memcpy(logical_to_physical, candidate_mapping,
           sizeof(logical_to_physical));
    memcpy(physical_block_used, candidate_block_used,
           sizeof(physical_block_used));
    *generation = candidate_generation;
    *sequence = candidate_sequence;
    *saved_cursor = candidate_cursor;
    return true;
}

static bool save_snapshot(uint32_t slot, uint64_t generation) {
    for (uint32_t i = 0; i < FLASH_LOGICAL_BLOCK_COUNT; ++i) {
        write_u16_le(mapping_snapshot_buffer + i * 2,
                     logical_to_physical[i]);
    }
    uint32_t map_crc = crc32(mapping_snapshot_buffer,
                             sizeof(mapping_snapshot_buffer));
    uint32_t base = snapshot_address(slot);

    for (uint32_t block = 0; block < FLASH_SNAPSHOT_BLOCK_COUNT; ++block) {
        if (!erase_physical_block(snapshot_block(slot) + block)) {
            return false;
        }
    }

    for (size_t offset = 0; offset < sizeof(mapping_snapshot_buffer);
         offset += W25Q128_PAGE_SIZE) {
        size_t remaining = sizeof(mapping_snapshot_buffer) - offset;
        size_t length = remaining < W25Q128_PAGE_SIZE
                            ? remaining
                            : W25Q128_PAGE_SIZE;
        if (!w25q128_program_page(base + (uint32_t)offset,
                                  mapping_snapshot_buffer + offset, length)) {
            return false;
        }
    }

    uint8_t header[W25Q128_PAGE_SIZE];
    memset(header, 0xFF, sizeof(header));
    write_u32_le(header, SNAPSHOT_MAGIC);
    write_u32_le(header + 4, SNAPSHOT_VERSION);
    write_u64_le(header + 8, generation);
    write_u64_le(header + 16, mapping_sequence);
    write_u32_le(header + 24, FLASH_LOGICAL_BLOCK_COUNT);
    write_u32_le(header + 28, map_crc);
    write_u32_le(header + 32, allocation_cursor);
    write_u32_le(header + 36, crc32(header, 36));
    write_u32_le(header + 40, SNAPSHOT_COMMIT);

    if (!w25q128_program_page(base + SNAPSHOT_HEADER_OFFSET, header,
                              sizeof(header))) {
        return false;
    }

    active_snapshot_slot = slot;
    snapshot_generation = generation;
    return true;
}

static bool append_mapping_record(uint32_t logical_block,
                                  uint16_t physical_block,
                                  uint64_t sequence) {
    if (next_journal_record >= JOURNAL_RECORD_COUNT) {
        return false;
    }

    uint8_t record[JOURNAL_RECORD_SIZE];
    write_u16_le(record, (uint16_t)logical_block);
    write_u16_le(record + 2, physical_block);
    write_u64_le(record + 4, sequence);
    write_u32_le(record + 12, crc32(record, 12));
    if (!w25q128_program_page(journal_record_address(next_journal_record),
                              record, sizeof(record))) {
        return false;
    }
    next_journal_record++;
    return true;
}

static bool checkpoint_mapping(void) {
    uint32_t next_slot =
        (active_snapshot_slot + 1u) % FLASH_SNAPSHOT_SLOT_COUNT;
    if (!save_snapshot(next_slot, snapshot_generation + 1u)) {
        return false;
    }
    return erase_journal();
}

static bool apply_journal_record(const uint8_t *record) {
    uint32_t logical_block =
        (uint32_t)record[0] | (uint32_t)record[1] << 8;
    uint32_t physical_block =
        (uint32_t)record[2] | (uint32_t)record[3] << 8;
    uint64_t sequence = read_u64_le(record + 4);

    if (logical_block >= FLASH_LOGICAL_BLOCK_COUNT ||
        physical_block >= FLASH_DATA_BLOCK_COUNT ||
        physical_block_used[physical_block] ||
        sequence != mapping_sequence + 1u) {
        return false;
    }

    uint16_t previous = logical_to_physical[logical_block];
    if (previous != UINT16_MAX) {
        physical_block_used[previous] = false;
    }
    logical_to_physical[logical_block] = (uint16_t)physical_block;
    physical_block_used[physical_block] = true;
    allocation_cursor = (physical_block + 1u) % FLASH_DATA_BLOCK_COUNT;
    mapping_sequence = sequence;
    return true;
}

static ftl_load_result_t load_translation_table(void) {
    bool snapshot_found = false;
    uint64_t best_generation = 0;

    memset(physical_block_used, 0, sizeof(physical_block_used));
    for (uint32_t slot = 0; slot < FLASH_SNAPSHOT_SLOT_COUNT; ++slot) {
        uint8_t header[W25Q128_PAGE_SIZE];
        uint32_t address =
            snapshot_address(slot) + SNAPSHOT_HEADER_OFFSET;
        if (!w25q128_read(address, header, sizeof(header))) {
            return FTL_LOAD_ERROR;
        }
        if (read_u32_le(header) != SNAPSHOT_MAGIC ||
            read_u32_le(header + 4) != SNAPSHOT_VERSION ||
            read_u32_le(header + 24) != FLASH_LOGICAL_BLOCK_COUNT ||
            read_u32_le(header + 36) != crc32(header, 36) ||
            read_u32_le(header + 40) != SNAPSHOT_COMMIT) {
            continue;
        }

        uint64_t generation = read_u64_le(header + 8);
        if (snapshot_found && generation <= best_generation) {
            continue;
        }

        uint64_t loaded_generation;
        uint64_t loaded_sequence;
        uint32_t loaded_cursor;
        if (!read_snapshot(slot, &loaded_generation, &loaded_sequence,
                           &loaded_cursor)) {
            continue;
        }
        active_snapshot_slot = slot;
        snapshot_generation = loaded_generation;
        mapping_sequence = loaded_sequence;
        allocation_cursor = loaded_cursor;
        best_generation = loaded_generation;
        snapshot_found = true;
    }

    if (!snapshot_found) {
        return FTL_LOAD_EMPTY;
    }

    const uint64_t snapshot_sequence = mapping_sequence;
    bool stale_journal_record = false;
    bool post_snapshot_record = false;
    uint32_t last_used_record = 0;
    bool journal_has_data = false;

    for (uint32_t i = 0; i < JOURNAL_RECORD_COUNT; ++i) {
        uint8_t record[JOURNAL_RECORD_SIZE];
        if (!w25q128_read(journal_record_address(i), record,
                          sizeof(record))) {
            return FTL_LOAD_ERROR;
        }

        bool is_erased = true;
        for (size_t byte = 0; byte < sizeof(record); ++byte) {
            if (record[byte] != 0xFF) {
                is_erased = false;
                break;
            }
        }
        if (is_erased) {
            continue;
        }

        journal_has_data = true;
        last_used_record = i + 1u;
        if (read_u32_le(record + 12) != crc32(record, 12)) {
            continue;
        }

        uint64_t sequence = read_u64_le(record + 4);
        if (sequence <= snapshot_sequence) {
            stale_journal_record = true;
            continue;
        }
        if (stale_journal_record || !apply_journal_record(record)) {
            return FTL_LOAD_ERROR;
        }
        post_snapshot_record = true;
    }

    if (stale_journal_record && post_snapshot_record) {
        return FTL_LOAD_ERROR;
    }
    if (stale_journal_record) {
        if (!erase_journal()) {
            return FTL_LOAD_ERROR;
        }
    } else {
        next_journal_record = journal_has_data ? last_used_record : 0;
    }

    return FTL_LOAD_OK;
}

static bool flash_region_erased(uint32_t address, size_t length) {
    uint8_t buffer[W25Q128_PAGE_SIZE];
    while (length > 0) {
        size_t chunk = length < sizeof(buffer) ? length : sizeof(buffer);
        if (!w25q128_read(address, buffer, chunk)) {
            return false;
        }
        for (size_t i = 0; i < chunk; ++i) {
            if (buffer[i] != 0xFF) {
                return false;
            }
        }
        address += (uint32_t)chunk;
        length -= chunk;
    }
    return true;
}

static bool initialize_blank_flash(void) {
    uint32_t metadata_address =
        physical_block_address(FLASH_DATA_BLOCK_COUNT);
    size_t metadata_length =
        (size_t)FLASH_METADATA_BLOCK_COUNT * W25Q128_SECTOR_SIZE;
    if (!flash_region_erased(0, W25Q128_SECTOR_SIZE) ||
        !flash_region_erased(metadata_address, metadata_length)) {
        return false;
    }

    for (uint32_t i = 0; i < FLASH_LOGICAL_BLOCK_COUNT; ++i) {
        logical_to_physical[i] = UINT16_MAX;
    }
    memset(physical_block_used, 0, sizeof(physical_block_used));
    active_snapshot_slot = 0;
    allocation_cursor = 0;
    next_journal_record = 0;
    snapshot_generation = 0;
    mapping_sequence = 0;
    return save_snapshot(0, 1u);
}

static DRESULT flush_erase_block_cache(void) {
    if (!erase_block_cache_valid || !erase_block_cache_dirty) {
        return RES_OK;
    }

    if (next_journal_record >= JOURNAL_RECORD_COUNT &&
        !checkpoint_mapping()) {
        return RES_ERROR;
    }

    uint32_t logical_block =
        (uint32_t)(erase_block_cache_start / FLASH_ERASE_BLOCK_SECTORS);
    uint32_t physical_block = allocation_cursor;
    uint32_t scanned = 0;
    while (physical_block_used[physical_block] &&
           scanned < FLASH_DATA_BLOCK_COUNT) {
        physical_block = (physical_block + 1u) % FLASH_DATA_BLOCK_COUNT;
        scanned++;
    }
    if (scanned == FLASH_DATA_BLOCK_COUNT ||
        !erase_physical_block(physical_block)) {
        return RES_ERROR;
    }

    uint32_t address = physical_block_address(physical_block);
    for (size_t offset = 0; offset < sizeof(erase_block_buffer);
         offset += W25Q128_PAGE_SIZE) {
        if (!w25q128_program_page(address + (uint32_t)offset,
                                  erase_block_buffer + offset,
                                  W25Q128_PAGE_SIZE)) {
            return RES_ERROR;
        }
    }

    uint64_t next_sequence = mapping_sequence + 1u;
    if (!append_mapping_record(logical_block, (uint16_t)physical_block,
                               next_sequence)) {
        disk_ready = false;
        return RES_ERROR;
    }

    uint16_t previous = logical_to_physical[logical_block];
    if (previous != UINT16_MAX) {
        physical_block_used[previous] = false;
    }
    logical_to_physical[logical_block] = (uint16_t)physical_block;
    physical_block_used[physical_block] = true;
    allocation_cursor = (physical_block + 1u) % FLASH_DATA_BLOCK_COUNT;
    mapping_sequence = next_sequence;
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

    uint32_t logical_block =
        (uint32_t)(block_start / FLASH_ERASE_BLOCK_SECTORS);
    uint16_t physical_block = logical_to_physical[logical_block];
    if (physical_block == UINT16_MAX) {
        memset(erase_block_buffer, 0xFF, sizeof(erase_block_buffer));
    } else if (!w25q128_read(physical_block_address(physical_block),
                             erase_block_buffer,
                             sizeof(erase_block_buffer))) {
        return RES_ERROR;
    }
    erase_block_cache_start = block_start;
    erase_block_cache_valid = true;
    erase_block_cache_dirty = false;
    return RES_OK;
}

/* Initialise the flash and recover its logical-to-physical block map. */
DSTATUS disk_initialize(BYTE pdrv) {
    if (pdrv != FLASH_DISK_NUMBER) {
        return STA_NOINIT;
    }

    disk_ready = false;
    erase_block_cache_valid = false;
    erase_block_cache_dirty = false;
    if (!w25q128_initialise()) {
        return STA_NOINIT;
    }

    ftl_load_result_t result = load_translation_table();
    if (result == FTL_LOAD_EMPTY && initialize_blank_flash()) {
        result = load_translation_table();
    }
    if (result != FTL_LOAD_OK) {
        return STA_NOINIT;
    }

    disk_ready = true;
    return 0;
}

DSTATUS disk_status(BYTE pdrv) {
    if (pdrv != FLASH_DISK_NUMBER || !disk_ready) {
        return STA_NOINIT;
    }
    return 0;
}

/* Translate logical sectors through the persistent erase-block map. */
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
        LBA_t block_start = sector - (sector % FLASH_ERASE_BLOCK_SECTORS);
        UINT offset_sectors = (UINT)(sector - block_start);
        UINT block_count = FLASH_ERASE_BLOCK_SECTORS - offset_sectors;
        if (block_count > count) {
            block_count = count;
        }
        size_t length = (size_t)block_count * FLASH_LOGICAL_SECTOR_SIZE;

        if (erase_block_cache_valid &&
            block_start == erase_block_cache_start) {
            memcpy(buff,
                   erase_block_buffer +
                       offset_sectors * FLASH_LOGICAL_SECTOR_SIZE,
                   length);
        } else {
            uint32_t logical_block =
                (uint32_t)(block_start / FLASH_ERASE_BLOCK_SECTORS);
            uint16_t physical_block = logical_to_physical[logical_block];
            if (physical_block == UINT16_MAX) {
                memset(buff, 0xFF, length);
            } else {
                uint32_t address =
                    physical_block_address(physical_block) +
                    offset_sectors * FLASH_LOGICAL_SECTOR_SIZE;
                if (!w25q128_read(address, buff, length)) {
                    return RES_ERROR;
                }
            }
        }

        sector += block_count;
        count -= block_count;
        buff += length;
    }
    return RES_OK;
}

/* Buffer partial writes and atomically remap complete 4 KiB blocks. */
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

/* Return the logical geometry and flush pending block writes. */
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

/* Reset the logical volume after an explicit user-requested format. */
bool flash_disk_format(void) {
    if (!w25q128_initialise()) {
        return false;
    }

    ftl_load_result_t result = load_translation_table();
    if (result == FTL_LOAD_OK) {
        for (uint32_t i = 0; i < FLASH_LOGICAL_BLOCK_COUNT; ++i) {
            logical_to_physical[i] = UINT16_MAX;
        }
        memset(physical_block_used, 0, sizeof(physical_block_used));
        allocation_cursor = 0;
        uint32_t next_slot =
            (active_snapshot_slot + 1u) % FLASH_SNAPSHOT_SLOT_COUNT;
        if (!save_snapshot(next_slot, snapshot_generation + 1u) ||
            !erase_journal()) {
            disk_ready = false;
            return false;
        }
    } else {
        for (uint32_t i = 0; i < FLASH_METADATA_BLOCK_COUNT; ++i) {
            if (!erase_physical_block(FLASH_DATA_BLOCK_COUNT + i)) {
                disk_ready = false;
                return false;
            }
        }
        for (uint32_t i = 0; i < FLASH_LOGICAL_BLOCK_COUNT; ++i) {
            logical_to_physical[i] = UINT16_MAX;
        }
        memset(physical_block_used, 0, sizeof(physical_block_used));
        active_snapshot_slot = 0;
        allocation_cursor = 0;
        next_journal_record = 0;
        mapping_sequence = 0;
        snapshot_generation = 0;
        if (!save_snapshot(0, 1u)) {
            disk_ready = false;
            return false;
        }
    }

    erase_block_cache_valid = false;
    erase_block_cache_dirty = false;
    disk_ready = true;
    return true;
}
