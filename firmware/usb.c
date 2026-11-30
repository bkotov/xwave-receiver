// SPDX-License-Identifier: GPL-3.0-or-later
// Keyboard, mouse and Consumer Control interfaces, one interrupt IN endpoint each.
#include <string.h>
#include "platform.h"
#include "usb.h"
#include "radio.h"
#include "standby.h"
#include "diagnostics.h"
#include "usb_descriptors.h"

// Fixed storage for an eight-report queue per endpoint. On overflow keep the
// newest absolute state, including releases. Motion in an evicted report is lost.
#define HID_QUEUE_DEPTH 8
struct queue_positions { uint8_t first, count; };
static uint8_t pop_report(struct queue_positions *q) {
    uint8_t i = q->first;
    q->first = (i + 1) % HID_QUEUE_DEPTH;
    q->count--;
    return i;
}
static uint8_t reserve_report(struct queue_positions *q) {
    if (q->count == HID_QUEUE_DEPTH) pop_report(q);
    uint8_t i = (q->first + q->count) % HID_QUEUE_DEPTH;
    q->count++;
    return i;
}

uint8_t usb_configured, boot_requested;
static uint8_t protocol[HID_INTERFACE_COUNT], idle[HID_INTERFACE_COUNT], buttons;
static __xdata uint8_t keys[KEYBOARD_REPORT_BYTES];
static __xdata uint8_t consumer[CONSUMER_REPORT_BYTES];
static __xdata uint8_t pending_consumer[HID_QUEUE_DEPTH][CONSUMER_REPORT_BYTES];
static const __code uint8_t * __xdata descriptor_tail;
static uint8_t descriptor_remaining;
static __xdata uint16_t idle_ms[HID_INTERFACE_COUNT];
static struct queue_positions key_queue, mouse_queue, consumer_queue;
static __xdata uint8_t pending_keys[HID_QUEUE_DEPTH][KEYBOARD_REPORT_BYTES];
static __xdata uint8_t pending_mouse[HID_QUEUE_DEPTH][MOUSE_REPORT_BYTES];
__xdata uint16_t stats[STAT_COUNT];
__xdata struct xwave_hid_reports decoded;

static uint8_t management_out_pending, submitted_a;

static void usb_init_endpoints(void) {
    inbulkval = (1 << 1) | (1 << 2) | (1 << 3);
    outbulkval = 0;
    inisoval = 0;
    outisoval = 0;
    binstaddr = 16;
    bin1addr = 32;
    bin2addr = 64;
    bin3addr = 96;
}

void usb_attach(void) {
    usbcon = 0x40;
    usbcs |= USB_DISCONNECT;
    delay_us(USB_DISCONNECT_US);
    usb_init_endpoints();
    usbcs &= ~USB_DISCONNECT;
}

static void usb_reset_state(void) {
    management_out_pending = 0;
    standby_reset();
    submitted_a = 0;
    key_queue.first = 0;
    key_queue.count = 0;
    mouse_queue.first = 0;
    mouse_queue.count = 0;
    memset(keys, 0, sizeof(keys));
    buttons = 0;
    consumer_queue.first = consumer_queue.count = 0;
    memset(consumer, 0, sizeof(consumer));
    radio_reset_history();
    for (uint8_t i = 0; i < HID_INTERFACE_COUNT; i++) {
        protocol[i] = 1;
        idle[i] = 0;
        idle_ms[i] = 0;
    }
}
// wLength is a little-endian 16-bit field.
static uint8_t control_reply_length(uint8_t available) {
    if (setupbuf[7] == 0 && setupbuf[6] < available)
        return setupbuf[6];
    return available;
}

static void send_descriptor_packet(const __code uint8_t *p, uint8_t length) {
    uint8_t n = length > sizeof(in0buf) ? sizeof(in0buf) : length;
    descriptor_remaining = length - n;
    if (descriptor_remaining)
        descriptor_tail = p + n;
    for (uint8_t i = 0; i < n; i++)
        in0buf[i] = p[i];
    in0bc = n;
}
static void send_descriptor(const __code uint8_t *p, uint8_t length) {
    send_descriptor_packet(p, control_reply_length(length));
}
static void send_diagnostic_report(void) {
    in0buf[0] = 'X';
    in0buf[1] = 'F';
    for (uint8_t i = 0; i < STAT_COUNT; i++) {
        in0buf[2 + 2 * i] = stats[i];
        in0buf[3 + 2 * i] = stats[i] >> 8;
    }
    in0bc = control_reply_length(FEATURE_SIZE);
}

static uint8_t mouse_report_size(void) {
    return protocol[MOUSE_INTERFACE] ? MOUSE_REPORT_BYTES : BOOT_MOUSE_BYTES;
}

static void send_input_state(uint8_t interface) {
    uint8_t n = KEYBOARD_REPORT_BYTES;
    if (interface == CONSUMER_INTERFACE) {
        n = control_reply_length(CONSUMER_REPORT_BYTES);
        for (uint8_t i = 0; i < n; i++)
            in0buf[i] = consumer[i];
        in0bc = n;
        return;
    }
    if (interface == MOUSE_INTERFACE)
        n = mouse_report_size();
    n = control_reply_length(n);
    for (uint8_t i = 0; i < n; i++)
        in0buf[i] = interface ? (i ? 0 : buttons) : keys[i];
    in0bc = n;
}

enum usb_request_type {
    USB_OUT_DEVICE = 0x00,
    USB_OUT_INTERFACE = 0x01,
    USB_IN_DEVICE = 0x80,
    USB_IN_INTERFACE = 0x81,
    HID_OUT_INTERFACE = 0x21,
    HID_IN_INTERFACE = 0xa1
};
enum usb_standard_request {
    USB_GET_STATUS = 0,
    USB_SET_ADDRESS = 5,
    USB_GET_DESCRIPTOR = 6,
    USB_GET_CONFIGURATION = 8,
    USB_SET_CONFIGURATION = 9,
    USB_GET_INTERFACE = 10,
    USB_SET_INTERFACE = 11
};
enum hid_class_request {
    HID_GET_REPORT = 1,
    HID_GET_IDLE = 2,
    HID_GET_PROTOCOL = 3,
    HID_SET_REPORT = 9,
    HID_SET_IDLE = 10,
    HID_SET_PROTOCOL = 11
};
enum { HID_INPUT_REPORT = 1, HID_FEATURE_REPORT = 3 };

static uint8_t get_descriptor(uint8_t type, uint8_t kind, uint8_t interface) {
    if (type == USB_IN_DEVICE && setupbuf[2] == 0) {
        if (kind == USB_DESC_DEVICE)
            send_descriptor(device, sizeof(device));
        else if (kind == USB_DESC_CONFIGURATION)
            send_descriptor(configuration, sizeof(configuration));
        else
            return 0;
    } else if (type == USB_IN_INTERFACE && interface < HID_INTERFACE_COUNT) {
        if (kind == USB_DESC_HID)
            send_descriptor(configuration + KEYBOARD_HID_OFFSET + HID_INTERFACE_BYTES * interface,
                            HID_DESCRIPTOR_BYTES);
        else if (kind != USB_DESC_REPORT)
            return 0;
        else if (interface == CONSUMER_INTERFACE)
            send_descriptor(consumer_desc, sizeof(consumer_desc));
        else if (interface == MOUSE_INTERFACE)
            send_descriptor(mouse_desc, sizeof(mouse_desc));
        else
            send_descriptor(keyboard_desc, sizeof(keyboard_desc));
    } else
        return 0;
    return 1;
}

static uint8_t standard_request(uint8_t type, uint8_t request) {
    uint8_t value = setupbuf[2], interface = setupbuf[4];
    switch (request) {
    case USB_GET_DESCRIPTOR:
        return get_descriptor(type, setupbuf[3], interface);
    case USB_SET_ADDRESS:
        return type == USB_OUT_DEVICE; // The controller applies the address after status.
    case USB_SET_CONFIGURATION:
        if (type != USB_OUT_DEVICE || value >= 2)
            return 0;
        usb_configured = value;
        usb_reset_state();
        break;
    case USB_GET_CONFIGURATION:
        if (type != USB_IN_DEVICE)
            return 0;
        in0buf[0] = usb_configured;
        in0bc = 1;
        break;
    case USB_GET_STATUS:
        if ((type & 0xfc) != USB_IN_DEVICE)
            return 0;
        in0buf[0] = 0;
        in0buf[1] = 0;
        in0bc = 2;
        break;
    case USB_SET_INTERFACE:
        return type == USB_OUT_INTERFACE && interface < HID_INTERFACE_COUNT && !value;
    case USB_GET_INTERFACE:
        if (type != USB_IN_INTERFACE || interface >= HID_INTERFACE_COUNT)
            return 0;
        in0buf[0] = 0;
        in0bc = 1;
        break;
    default:
        return 0;
    }
    return 1;
}

static uint8_t get_hid_report(uint8_t interface, uint8_t kind) {
    if (kind == HID_INPUT_REPORT)
        send_input_state(interface);
    else if (kind == HID_FEATURE_REPORT && interface == KEYBOARD_INTERFACE)
        send_diagnostic_report();
    else if (kind == HID_FEATURE_REPORT && interface == CONSUMER_INTERFACE) {
        in0buf[0] = 'X';
        in0buf[1] = 'W';
        in0buf[2] = 1; // Management protocol version
        in0buf[3] = link_mode;
        in0buf[4] = standby_entries;
        in0buf[5] = wake_count;
        in0buf[6] = withheld_acks;
        in0buf[7] = withheld_acks >> 8;
        in0bc = control_reply_length(MANAGEMENT_BYTES);
    } else
        return 0;
    return 1;
}

static uint8_t hid_request(uint8_t type, uint8_t request) {
    uint8_t value = setupbuf[2], value_high = setupbuf[3], interface = setupbuf[4];
    if (interface >= HID_INTERFACE_COUNT)
        return 0;
    switch (request) {
    case HID_GET_REPORT:
        return type == HID_IN_INTERFACE && !value && get_hid_report(interface, value_high);
    case HID_SET_REPORT:
        if (type != HID_OUT_INTERFACE || !usb_configured || interface != CONSUMER_INTERFACE ||
            setupbuf[5] || value_high != HID_FEATURE_REPORT || value ||
            setupbuf[6] != MANAGEMENT_BYTES || setupbuf[7])
            return 0;
        management_out_pending = 1;
        out0bc = 0;
        break;
    case HID_SET_PROTOCOL:
        if (type != HID_OUT_INTERFACE || interface >= CONSUMER_INTERFACE || value >= 2)
            return 0;
        protocol[interface] = value;
        break;
    case HID_GET_PROTOCOL:
        if (type != HID_IN_INTERFACE || interface >= CONSUMER_INTERFACE)
            return 0;
        in0buf[0] = protocol[interface];
        in0bc = 1;
        break;
    case HID_SET_IDLE:
        if (type != HID_OUT_INTERFACE || value)
            return 0;
        idle[interface] = value_high;
        idle_ms[interface] = 0;
        break;
    case HID_GET_IDLE:
        if (type != HID_IN_INTERFACE)
            return 0;
        in0buf[0] = idle[interface];
        in0bc = 1;
        break;
    default:
        return 0;
    }
    return 1;
}

static void usb_handle_setup(void) {
    uint8_t type = setupbuf[0], request = setupbuf[1];
    uint8_t accepted;
    // A new SETUP supersedes any pending descriptor or management data stage.
    management_out_pending = 0;
    descriptor_remaining = 0;
    if (type == HID_IN_INTERFACE || type == HID_OUT_INTERFACE)
        accepted = hid_request(type, request);
    else
        accepted = standard_request(type, request);

    if (!accepted)
        ep0cs = 1;
    else if (!descriptor_remaining && !management_out_pending)
        ep0cs = 2;
}
// The loss trace follows usage 0x04 (A) in the three mapped key slots.
#define REPORT_HAS_A(keys) ((keys)[2] == 4 || (keys)[3] == 4 || (keys)[4] == 4)

static void send_keys(const __xdata uint8_t *report) {
    for (uint8_t i = 0; i < KEYBOARD_REPORT_BYTES; i++)
        in1buf[i] = report[i];
    uint8_t a = REPORT_HAS_A(report);
    if (a)
        stats[USB_A]++;
    if (a != submitted_a) {
        stats[a ? USB_A_DOWN : USB_A_UP]++;
        submitted_a = a;
    }
    in1bc = KEYBOARD_REPORT_BYTES;
    idle_ms[0] = 0;
}
static void send_mouse(const __xdata uint8_t *report) {
    if (report && (report[1] || report[2]))
        stats[USB_MOTION]++;
    // Idle reports retain button state and carry zero relative deltas.
    in2buf[0] = report ? report[0] : buttons;
    for (uint8_t i = 1; i < MOUSE_REPORT_BYTES; i++)
        in2buf[i] = report ? report[i] : 0;
    in2bc = mouse_report_size();
    idle_ms[1] = 0;
}
static void send_consumer(const __xdata uint8_t *usage) {
    in3buf[0] = usage[0];
    in3buf[1] = usage[1];
    in3bc = CONSUMER_REPORT_BYTES;
    idle_ms[CONSUMER_INTERFACE] = 0;
}
enum { USB_EP0_IN_BUSY = 0x04, USB_EP0_OUT_BUSY = 0x08, USB_IRQ_SETUP = 0x01, USB_IRQ_SOF = 0x02, USB_IRQ_RESET = 0x10, USB_IN_BUSY = 0x02 };
// One start-of-frame tick is one millisecond. HID idle rates count four-ms units.
static void service_hid_idle_rates(void) {
    for (uint8_t i = 0; i < HID_INTERFACE_COUNT; i++)
        if (usb_configured && idle[i]) {
            if (idle_ms[i] < 4u * idle[i])
                idle_ms[i]++;
            if (idle_ms[i] == 4u * idle[i]) {
                if (i == KEYBOARD_INTERFACE && !key_queue.count && !(in1cs & USB_IN_BUSY))
                    send_keys(keys);
                if (i == MOUSE_INTERFACE && !mouse_queue.count && !(in2cs & USB_IN_BUSY))
                    send_mouse(0);
                if (i == CONSUMER_INTERFACE && !consumer_queue.count && !(in3cs & USB_IN_BUSY))
                    send_consumer(consumer);
            }
        }
}

static void receive_management_command(void) {
    static const __code uint8_t command[MANAGEMENT_BYTES] = {'X','W','B','O','O','T',1,0};
    management_out_pending = 0;
    if (out0bc != sizeof(command)) {
        ep0cs = 1;
        return;
    }
    for (uint8_t i = 0; i < sizeof(command); i++) {
        if (out0buf[i] != command[i]) {
            ep0cs = 1;
            return;
        }
    }
    ep0cs = 2;
    boot_requested = 1;
}

void usb_poll(void) {
    if (usbirq & USB_IRQ_RESET) {
        descriptor_remaining = 0;
        usb_configured = 0;
        usb_init_endpoints();
        usb_reset_state();
        usbirq = USB_IRQ_RESET;
    }
    if (usbirq & USB_IRQ_SETUP) {
        usb_handle_setup();
        usbirq = USB_IRQ_SETUP;
    } else if (management_out_pending && !(ep0cs & USB_EP0_OUT_BUSY)) {
        receive_management_command();
    } else if (descriptor_remaining && !(ep0cs & USB_EP0_IN_BUSY)) {
        send_descriptor_packet(descriptor_tail, descriptor_remaining);
        if (!descriptor_remaining)
            ep0cs = 2;
    }
    if (usb_configured && key_queue.count && !(in1cs & USB_IN_BUSY))
        send_keys(pending_keys[pop_report(&key_queue)]);
    if (usb_configured && mouse_queue.count && !(in2cs & USB_IN_BUSY)) {
        const __xdata uint8_t *m = pending_mouse[pop_report(&mouse_queue)];
        send_mouse(m);
    }
    if (usb_configured && consumer_queue.count && !(in3cs & USB_IN_BUSY))
        send_consumer(pending_consumer[pop_report(&consumer_queue)]);
    if (usbirq & USB_IRQ_SOF) {
        usbirq = USB_IRQ_SOF;
        if (usb_configured)
            standby_tick();
        service_hid_idle_rates();
    }
}
void usb_queue_input(void) {
    stats[VALID_NEW_INPUT]++;
    uint8_t a = REPORT_HAS_A(decoded.keyboard);
    if (a)
        stats[RF_A]++;
    if (a != REPORT_HAS_A(keys))
        stats[a ? RF_A_DOWN : RF_A_UP]++;
    if (decoded.mouse[1] || decoded.mouse[2])
        stats[RF_MOTION]++;
    if (memcmp(keys, decoded.keyboard, sizeof(keys))) {
        if (key_queue.count == HID_QUEUE_DEPTH)
            stats[KEY_OVERFLOW]++;
        memcpy(keys, decoded.keyboard, sizeof(keys));
        memcpy(pending_keys[reserve_report(&key_queue)], keys, sizeof(keys));
    }
    if (consumer[0] != decoded.consumer[0] || consumer[1] != decoded.consumer[1]) {
        uint8_t slot = reserve_report(&consumer_queue);
        for (uint8_t i = 0; i < CONSUMER_REPORT_BYTES; i++)
            pending_consumer[slot][i] = consumer[i] = decoded.consumer[i];
    }
    if (buttons != decoded.mouse[0] || decoded.mouse[1] || decoded.mouse[2] ||
        (protocol[MOUSE_INTERFACE] && decoded.mouse[3])) {
        if (mouse_queue.count == HID_QUEUE_DEPTH)
            stats[MOUSE_OVERFLOW]++;
        buttons = decoded.mouse[0];
        memcpy(pending_mouse[reserve_report(&mouse_queue)], decoded.mouse, sizeof(decoded.mouse));
    }
}
