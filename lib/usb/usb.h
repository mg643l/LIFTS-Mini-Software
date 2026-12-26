#ifndef USB_H
#define USB_H

#include <stdbool.h>

bool usb_init(bool mass_storage_mode);
void usb_task(void);
bool usb_cdc_connected(void);
bool usb_mass_storage_mode(void);
int usb_printf(const char *format, ...);

#endif
