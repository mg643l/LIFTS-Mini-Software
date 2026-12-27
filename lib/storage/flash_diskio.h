#ifndef FLASH_DISKIO_H
#define FLASH_DISKIO_H

#include <stdbool.h>

/* Reinitialize the logical volume after an explicit user-requested format.
 * Existing volumes from the direct-mapped layout must be formatted once. */
bool flash_disk_format(void);

#endif
