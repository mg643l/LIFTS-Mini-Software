#ifndef USB_H
#define USB_H

#include <stdbool.h>

/* Initialise TinyUSB and select CDC or mass-storage mode. */
bool usb_initialise(bool mass_storage_mode);
/* Service the TinyUSB device stack. */
void usb_task(void);
/* Return whether a host is connected to the CDC interface. */
bool usb_cdc_connected(void);
/* Return the selected USB operating mode. */
bool usb_mass_storage_mode(void);
/* Format and write text to the connected CDC host. */
int usb_printf(const char *format, ...);

#endif
