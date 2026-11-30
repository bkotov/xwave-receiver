// Host regression for the USB scheduling path. Compile without SDCC.
#include <assert.h>
#include <stdint.h>
#define __code
#define NRF24LU1P_H
static uint8_t usbcon, usbcs;
static void delay_us(uint16_t us) { (void)us; }
static uint8_t in3cs, in3bc, in3buf[64], bin3addr;
static uint8_t in2cs, in2bc, in2buf[64];
static uint8_t inbulkval,outbulkval,inisoval,outisoval,binstaddr,bin1addr,bin2addr;
static uint8_t out0buf[64], out0bc;
static uint8_t in0buf[64],in1buf[64],setupbuf[8],in0bc,in1bc,ep0cs,in1cs,usbirq;
#include "input.h"
#include "usb.c"

static struct rx_history history;
void radio_reset_history(void) { history.seen = 0; }
// Walk the configuration as a host would and compare each interface's
// embedded HID descriptor with its separate GET_DESCRIPTOR response.
static void check_interface_descriptors(void) {
    uint8_t config[84];
    setupbuf[0] = 0x80;
    setupbuf[1] = 6;
    setupbuf[3] = 2;
    setupbuf[6] = sizeof(config);
    usb_handle_setup();
    assert(in0bc == 64 && descriptor_remaining == 20);
    memcpy(config, in0buf, in0bc);

    usbirq = 0;
    ep0cs = USB_EP0_IN_BUSY;
    usb_poll();
    assert(in0bc == 64 && descriptor_remaining == 20);
    ep0cs = 0;
    usb_poll();
    assert(in0bc == 20 && ep0cs == 2 && !descriptor_remaining);
    memcpy(config + 64, in0buf, in0bc);
    uint8_t total = sizeof(config);
    assert(config[2] == total && config[4] == 3);
    uint8_t interface = 0xff;
    unsigned hid_count = 0;
    for (uint8_t offset = 0; offset < total; offset += config[offset]) {
        uint8_t length = config[offset];
        assert(length >= 2 && offset + length <= total);
        uint8_t type = config[offset + 1];
        if (type == 4) {
            assert(length == 9);
            interface = config[offset + 2];
        } else if (type == 0x21) {
            assert(length == 9 && interface == hid_count);
            setupbuf[0] = 0x81;
            setupbuf[3] = 0x21;
            setupbuf[4] = interface;
            usb_handle_setup();
            assert(in0bc == length && !memcmp(in0buf, config + offset, length));

            setupbuf[3] = 0x22;
            usb_handle_setup();
            assert(in0bc == config[offset + 7]);
            assert(in0buf[0] == 5 && in0buf[1] == (interface == 2 ? 0x0c : 1) && in0buf[2] == 9);
            assert(in0buf[3] == (interface == 0 ? 6 : interface == 1 ? 2 : 1));
            hid_count++;
        }
    }
    assert(hid_count == 3);
    memset(setupbuf, 0, sizeof(setupbuf));
}

// A zero low byte means different things for wLength 0 and wLength 256.
static void check_control_reply_lengths(void) {
    static const struct {
        uint8_t type, request, kind, interface, full_length;
    } cases[] = {
        {0x80, 6, 1, 0, 18},                 // Device descriptor
        {0xa1, 1, 3, 2, MANAGEMENT_BYTES},   // Standby status
        {0xa1, 1, 1, 0, 8},                  // Keyboard input report
        {0xa1, 1, 1, 1, MOUSE_REPORT_BYTES},                  // Mouse input report
        {0xa1, 1, 1, 2, 2},                  // Consumer Control usage
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        setupbuf[0] = cases[i].type;
        setupbuf[1] = cases[i].request;
        setupbuf[3] = cases[i].kind;
        setupbuf[4] = cases[i].interface;
        setupbuf[6] = 0;
        setupbuf[7] = 0;
        usb_handle_setup();
        assert(in0bc == 0 && ep0cs == 2);
        setupbuf[6] = 2;
        usb_handle_setup();
        assert(in0bc == 2);
        setupbuf[6] = 0;
        setupbuf[7] = 1;
        usb_handle_setup();
        assert(in0bc == cases[i].full_length);
    }
    memset(setupbuf, 0, sizeof(setupbuf));
}

static void check_standby(void) {
    usb_reset_state();
    for (unsigned i = 0; i < INPUT_IDLE_MS - 1; i++) {
        note_input_activity(); // Neutral reports must not restart the timer.
        standby_tick();
    }
    assert(link_mode == LINK_ACTIVE);
    standby_tick();
    assert(link_mode == WITHHOLD_ACK);
    history.seen = 1;
    for (unsigned i = 0; i < RADIO_QUIET_MS - 1; i++)
        standby_tick();
    standby_receive_packet(); // Presence restarts the quiet interval.
    for (unsigned i = 0; i < RADIO_QUIET_MS - 1; i++)
        standby_tick();
    assert(link_mode == WITHHOLD_ACK && history.seen);
    standby_tick();
    assert(link_mode == LISTEN_FOR_WAKE && !history.seen);
    standby_receive_packet();
    assert(link_mode == LINK_ACTIVE);

    decoded.consumer[1] = 1;
    note_input_activity();
    assert(link_mode == LINK_ACTIVE);
    for (unsigned i = 0; i <= INPUT_IDLE_MS; i++)
        standby_tick();
    assert(link_mode == LINK_ACTIVE);
    decoded.consumer[1] = 0;
    note_input_activity();
    for (unsigned i = 0; i < INPUT_IDLE_MS - 1; i++)
        standby_tick();
    assert(link_mode == LINK_ACTIVE);
    standby_tick();
    assert(link_mode == WITHHOLD_ACK);
    standby_receive_packet();
    note_input_activity(); // A neutral report leaves ACKs suppressed.
    assert(link_mode == WITHHOLD_ACK);
    decoded.mouse[1] = 1;
    note_input_activity();
    assert(link_mode == LINK_ACTIVE);
    decoded.mouse[1] = 0;
}

static void check_management(void) {
    const uint8_t setup[] = {0x21, 9, 0, 3, CONSUMER_INTERFACE, 0, 8, 0};
    usb_configured = 1;
    memcpy(setupbuf, setup, sizeof(setup));
    ep0cs = 0;
    usb_handle_setup();
    assert(management_out_pending && !boot_requested && ep0cs == 0);
    setupbuf[4] = KEYBOARD_INTERFACE;
    usb_handle_setup();
    assert(!management_out_pending && ep0cs == 1);

    memcpy(setupbuf, setup, sizeof(setup));
    usb_handle_setup();
    out0bc = 8;
    memcpy(out0buf, "XWBOOTxx", 8);
    receive_management_command();
    assert(!boot_requested && ep0cs == 1);
    usb_handle_setup();
    out0buf[6] = 1;
    out0buf[7] = 0;
    out0bc = 8;
    receive_management_command();
    assert(boot_requested && ep0cs == 2);
    boot_requested = 0;
    usb_configured = 0;
    memset(setupbuf, 0, sizeof(setupbuf));
}

int main(void) {
    check_standby();
    check_management();
    check_interface_descriptors();
    usb_reset_state();
    check_control_reply_lengths();
    init_xwave_link();
    uint8_t junk[FIFO_BYTES]={0};
    uint8_t alignment=0;
    assert(validate_fifo(junk,&history,&alignment)==BAD_GUARD);
    assert(map_long_input(junk,0,&decoded)==OTHER_LONG);
    usb_configured=1; usb_reset_state();
    in3cs = USB_IN_BUSY;
    decoded.consumer[0] = 0x83;
    decoded.consumer[1] = 1;
    usb_queue_input();
    usb_queue_input();
    decoded.consumer[0] = decoded.consumer[1] = 0;
    usb_queue_input();
    usb_poll();
    assert(consumer_queue.count == 2);
    in3cs = 0;
    usb_poll();
    assert(in3bc == 2 && in3buf[0] == 0x83 && in3buf[1] == 1);
    usb_poll();
    assert(in3buf[0] == 0 && in3buf[1] == 0 && !consumer_queue.count);
    in2cs=2; // The host has not yet consumed the previous mouse report.
    uint8_t data[16]={0x61,0x32,0,12,0,0,0,4};
    assert(xwave_map_input(data,sizeof(data),&decoded)); usb_queue_input();
    decoded.keyboard[2]=0; decoded.mouse[1]=0; usb_queue_input();
    usb_poll(); assert(in1bc==8 && in1buf[2]==4 && mouse_queue.count==1);
    usb_poll(); assert(in1buf[2]==0 && !key_queue.count);
    in2cs=0; usb_poll(); assert(in2buf[1]==12 && !mouse_queue.count);
    for (unsigned i = 0; i < 2; i++) {
        data[XWAVE_DELTA_X] = 0;
        data[XWAVE_FIRST_KEY] = 0;
        data[XWAVE_WHEEL] = i ? 0xff : 1;
        assert(xwave_map_input(data, sizeof(data), &decoded));
        usb_queue_input();
        usb_poll();
        assert(in2bc == 4 && in2buf[1] == 0 && in2buf[2] == 0 && in2buf[3] == data[XWAVE_WHEEL]);
    }
    protocol[MOUSE_INTERFACE] = 0;
    usb_queue_input();
    assert(mouse_queue.count == 0);
    decoded.mouse[0] = 1;
    usb_queue_input();
    usb_poll();
    assert(in2bc == 3 && in2buf[0] == 1);
    decoded.mouse[3] = 0;
    in1cs=2;
    for(uint8_t i=0;i<12;i++) { decoded.keyboard[2]=(i%2)?0:4; usb_queue_input(); }
    assert(key_queue.count == HID_QUEUE_DEPTH);
    in1cs=0;
    while(key_queue.count) usb_poll();
    assert(in1buf[2]==0);
    // Keyboard has input reports only. Management stays on the Consumer interface.
    setupbuf[0] = HID_IN_INTERFACE;
    setupbuf[1] = HID_GET_REPORT;
    setupbuf[3] = HID_FEATURE_REPORT;
    setupbuf[4] = KEYBOARD_INTERFACE;
    setupbuf[6] = 64;
    usb_handle_setup();
    assert(ep0cs == 1);
    setupbuf[4] = CONSUMER_INTERFACE;
    memset(in0buf, 0xff, MANAGEMENT_BYTES);
    usb_handle_setup();
    assert(ep0cs == 2 && in0bc == MANAGEMENT_BYTES);
    assert(memcmp(in0buf, "XW\x01", 3) == 0 && in0buf[3] == link_mode);
    for (unsigned i = 4; i < MANAGEMENT_BYTES; i++)
        assert(in0buf[i] == 0);
    return 0;
}
