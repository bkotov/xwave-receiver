// SPDX-License-Identifier: GPL-3.0-or-later
// USB device, configuration and boot keyboard/mouse HID report descriptors.
enum usb_descriptor_type {
    USB_DESC_DEVICE = 1, USB_DESC_CONFIGURATION = 2,
    USB_DESC_INTERFACE = 4, USB_DESC_ENDPOINT = 5,
    USB_DESC_HID = 0x21, USB_DESC_REPORT = 0x22
};
enum hid_interface { KEYBOARD_INTERFACE, MOUSE_INTERFACE, CONSUMER_INTERFACE, HID_INTERFACE_COUNT };
// Offsets of the HID descriptors within the packed configuration descriptor.
enum {
    HID_DESCRIPTOR_BYTES = 9,
    KEYBOARD_HID_OFFSET = 9 + 9,
    HID_INTERFACE_BYTES = 9 + HID_DESCRIPTOR_BYTES + 7
};

static __code const uint8_t device[] = {
    18, USB_DESC_DEVICE, 0x00, 0x02, 0, 0, 0, 64,
    0x15, 0x19, 0x02, 0x01, // VID 0x1915, PID 0x0102
    0x29, 0x58, 0, 0, 0, 1  // Device release 0x5829, one configuration
};
static __code const uint8_t keyboard_desc[] = {
    // Keyboard application and eight modifier bits.
    5, 1, 9, 6, 0xa1, 1, 5, 7, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0, 0x25, 1,
    0x75, 1, 0x95, 8, 0x81, 2, 0x75, 8, 0x95, 1, 0x81, 1,
    // Six key slots, followed by the vendor diagnostic feature report.
    0x19, 0, 0x2a, 0xff, 0, 0x26, 0xff, 0, 0x95, 6, 0x81, 0,
    6, 0x31, 0xff, 9, 3, 0x75, 8, 0x95, FEATURE_SIZE, 0xb1, 2, 0xc0
};
static __code const uint8_t mouse_desc[] = {
    // Mouse pointer with two buttons and six padding bits.
    5, 1, 9, 2, 0xa1, 1, 9, 1, 0xa1, 0, 5, 9, 0x19, 1, 0x29, 2, 0x15, 0, 0x25, 1,
    0x75, 1, 0x95, 2, 0x81, 2, 0x95, 6, 0x81, 1, 5, 1, 9, 0x30, 9, 0x31, 9, 0x38,
    // Signed relative X, Y and vertical wheel.
    0x15, 0x80, 0x25, 0x7f, 0x75, 8, 0x95, 3, 0x81, 6, 0xc0, 0xc0
};
enum { CONSUMER_USAGE_MAX = 0x0223 }; // AC Home, the highest observed usage.
enum { MANAGEMENT_BYTES = 8 };
static __code const uint8_t consumer_desc[] = {
    5, 0x0c, 9, 1, 0xa1, 1,                 // Consumer Control application
    0x19, 0, 0x2a, CONSUMER_USAGE_MAX & 0xff, CONSUMER_USAGE_MAX >> 8,  // Usages 0 through the highest verified button
    0x15, 0, 0x26, CONSUMER_USAGE_MAX & 0xff, CONSUMER_USAGE_MAX >> 8,  // Array index equals the Consumer usage
    0x75, 16, 0x95, 1, 0x81, 0,              // One little-endian usage, zero on release
    6, 0x31, 0xff, 9, 4, 0x15, 0, 0x26, 0xff, 0,
    0x75, 8, 0x95, MANAGEMENT_BYTES, 0xb1, 2, 0xc0 // Vendor management feature
};
static __code const uint8_t configuration[] = {
    9, USB_DESC_CONFIGURATION, 9 + HID_INTERFACE_BYTES * HID_INTERFACE_COUNT, 0, HID_INTERFACE_COUNT, 1, 0, 0x80, 49,

    9, USB_DESC_INTERFACE, KEYBOARD_INTERFACE, 0, 1, 3, 1, 1, 0,
    HID_DESCRIPTOR_BYTES, USB_DESC_HID, 0x11, 1, 0, 1, USB_DESC_REPORT, sizeof(keyboard_desc), 0,
    7, USB_DESC_ENDPOINT, 0x81, 3, 8, 0, 1,

    9, USB_DESC_INTERFACE, MOUSE_INTERFACE, 0, 1, 3, 1, 2, 0,
    HID_DESCRIPTOR_BYTES, USB_DESC_HID, 0x11, 1, 0, 1, USB_DESC_REPORT, sizeof(mouse_desc), 0,
    7, USB_DESC_ENDPOINT, 0x82, 3, MOUSE_REPORT_BYTES, 0, 1,

    9, USB_DESC_INTERFACE, CONSUMER_INTERFACE, 0, 1, 3, 0, 0, 0,
    HID_DESCRIPTOR_BYTES, USB_DESC_HID, 0x11, 1, 0, 1, USB_DESC_REPORT, sizeof(consumer_desc), 0,
    7, USB_DESC_ENDPOINT, 0x83, 3, CONSUMER_REPORT_BYTES, 0, 1
};
