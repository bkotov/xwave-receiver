// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

enum { KEYBOARD_REPORT_BYTES = 8, MOUSE_REPORT_BYTES = 3, CONSUMER_REPORT_BYTES = 2 };

struct xwave_hid_reports {
    uint8_t keyboard[KEYBOARD_REPORT_BYTES];
    uint8_t mouse[MOUSE_REPORT_BYTES];
    uint8_t consumer[CONSUMER_REPORT_BYTES];
};
