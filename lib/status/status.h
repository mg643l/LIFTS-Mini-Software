#ifndef STATUS_H
#define STATUS_H

#include "ff.h"

#include <stdbool.h>

/* Record and optionally send a human-readable error. */
void status_report_error(const char *message);
/* Convert a FatFs result into a human-readable error report. */
void status_report_fatfs_error(const char *operation, FRESULT result);
/* Retry delivery of an error that could not previously be sent. */
void status_report_pending(void);
/* Print the latest status over the CDC serial interface. */
void status_print(void);
/* Return whether any error has been recorded. */
bool status_has_error(void);

#endif
