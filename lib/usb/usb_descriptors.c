#include "tusb.h"
#include <string.h>

#include "usb/usb.h"

/* USB identity shared by both operating modes. */
#define USB_VID 0x2E8A
#define USB_PID 0x0009

enum {
    ITF_NUM_CDC = 0,
    ITF_NUM_CDC_DATA,
    ITF_NUM_TOTAL
};

enum {
    STRID_LANGID = 0,
    STRID_MANUFACTURER,
    STRID_PRODUCT,
    STRID_CDC,
    STRID_MSC
};

#define USB_CDC_EP_CMD 0x81
#define USB_CDC_EP_OUT 0x02
#define USB_CDC_EP_IN 0x82
#define USB_MSC_EP_OUT 0x01
#define USB_MSC_EP_IN 0x81

static const tusb_desc_device_t device_descriptor = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = STRID_MANUFACTURER,
    .iProduct = STRID_PRODUCT,
    .iSerialNumber = 0,
    .bNumConfigurations = 1
};

static const tusb_desc_device_t mass_storage_device_descriptor = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0,
    .bDeviceSubClass = 0,
    .bDeviceProtocol = 0,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = STRID_MANUFACTURER,
    .iProduct = STRID_PRODUCT,
    .iSerialNumber = 0,
    .bNumConfigurations = 1
};

static const uint8_t cdc_configuration_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(
        1,
        ITF_NUM_TOTAL,
        0,
        TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN,
        0x00,
        100
    ),
    TUD_CDC_DESCRIPTOR(
        ITF_NUM_CDC,
        STRID_CDC,
        USB_CDC_EP_CMD,
        8,
        USB_CDC_EP_OUT,
        USB_CDC_EP_IN,
        64
    )
};

static const uint8_t mass_storage_configuration_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(
        1,
        1,
        0,
        TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN,
        0x00,
        100
    ),
    TUD_MSC_DESCRIPTOR(
        0,
        STRID_MSC,
        USB_MSC_EP_OUT,
        USB_MSC_EP_IN,
        64
    )
};

static const char *const string_descriptors[] = {
    (const char[]){0x09, 0x04},
    "LIFTS",
    "LIFTS Mini Data",
    "CDC",
    "Flash Storage"
};

/* Return the device descriptor appropriate to the active operating mode. */
const uint8_t *tud_descriptor_device_cb(void) {
    if (usb_mass_storage_mode()) {
        return (const uint8_t *)&mass_storage_device_descriptor;
    }
    return (const uint8_t *)&device_descriptor;
}

/* Return the CDC or mass-storage configuration descriptor. */
const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return usb_mass_storage_mode()
               ? mass_storage_configuration_descriptor
               : cdc_configuration_descriptor;
}

/* Build a USB string descriptor on demand. */
const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    static uint16_t descriptor[32];
    size_t char_count;

    if (index == STRID_LANGID) {
        descriptor[1] = 0x0409;
        char_count = 1;
    } else {
        if (index >= sizeof(string_descriptors) / sizeof(string_descriptors[0])) {
            return NULL;
        }

        const char *string = string_descriptors[index];
        char_count = strlen(string);
        if (char_count > 31) {
            char_count = 31;
        }

        for (size_t i = 0; i < char_count; ++i) {
            descriptor[1 + i] = (uint8_t)string[i];
        }
    }

    descriptor[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * char_count + 2));
    return descriptor;
}
