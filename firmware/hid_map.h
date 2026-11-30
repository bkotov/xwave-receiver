// Map a validated, dewhitened Xwave application report to USB boot keyboard
// relative mouse and Consumer Control report bodies.
#ifndef XWAVE_HID_MAP_H
#define XWAVE_HID_MAP_H
#include "hid_reports.h"

enum { XWAVE_INPUT_BYTES = 16 };
enum xwave_input_offset {
    XWAVE_BUTTONS = 2,
    XWAVE_DELTA_X = 3,
    XWAVE_DELTA_Y = 4,
    XWAVE_WHEEL = 5,
    XWAVE_MODIFIERS = 6,
    XWAVE_FIRST_KEY = 7,
    XWAVE_CONSUMER = 13
};

static uint8_t xwave_map_input(const uint8_t *payload, uint8_t length,
                               struct xwave_hid_reports *reports) {
    uint8_t i;
    if (length != XWAVE_INPUT_BYTES || payload[0] != 0x61 || payload[1] != 0x32)
        return 0;
    reports->keyboard[0] = payload[XWAVE_MODIFIERS];
    reports->keyboard[1] = 0;
    reports->keyboard[2] = payload[XWAVE_FIRST_KEY];
    reports->keyboard[3] = payload[XWAVE_FIRST_KEY + 1];
    reports->keyboard[4] = payload[XWAVE_FIRST_KEY + 2];
    for (i = 5; i < 8; i++)
        reports->keyboard[i] = 0;
    reports->mouse[0] = payload[XWAVE_BUTTONS] & 3;
    reports->mouse[1] = payload[XWAVE_DELTA_X];
    reports->mouse[2] = payload[XWAVE_DELTA_Y]; // Signed Y delta: up is negative, down is positive.
    reports->mouse[3] = payload[XWAVE_WHEEL];
    reports->consumer[0] = payload[XWAVE_CONSUMER];
    reports->consumer[1] = payload[XWAVE_CONSUMER + 1];
    return 1;
}
#endif
