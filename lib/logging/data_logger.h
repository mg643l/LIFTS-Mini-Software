#ifndef DATA_LOGGER_H
#define DATA_LOGGER_H

#include "ff.h"

#include <stdbool.h>

/* Mount the filesystem and create a new log file. */
FRESULT data_logger_start(void);
/* Append one generated row when the log has room. */
FRESULT data_logger_write_random_row(void);
/* Flush and close the active log file. */
FRESULT data_logger_close(void);
/* Format the flash volume and restore its volume label. */
FRESULT data_logger_format(void);
/* Return whether a log file is currently open. */
bool data_logger_is_open(void);

#endif
