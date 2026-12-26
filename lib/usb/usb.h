#ifndef USB_H
#define USB_H

#include <stdbool.h>

bool usb_init(void);
void usb_task(void);
bool usb_cdc_connected(void);
int usb_printf(const char *format, ...);

#endif
