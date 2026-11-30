// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "rx_result.h"

// Counter order is the USB feature report ABI.
enum diagnostic_counter {
    RADIO_HITS,
    VALID_NEW_INPUT,
    RF_A,
    RF_MOTION,
    USB_A,
    USB_MOTION,
    KEY_OVERFLOW,
    MOUSE_OVERFLOW,
    FIFO_FULL,
    RF_A_DOWN,
    RF_A_UP,
    USB_A_DOWN,
    USB_A_UP,
    PARSE_BASE,
    ACK_REQUEST = PARSE_BASE + NEW_INPUT + 1,
    ACK_SENT,
    ACK_FAILED,
    NO_ACK_REQUEST,
    REJECT_PREFIX,
    REJECT_PIPE_BYTE,
    RX_SPI_SETTING,
    CPU_CLOCK_SETTING,
    PREFIX_ACK,
    STAT_COUNT
};
#define FEATURE_SIZE (2 + 2 * STAT_COUNT)
// Read-only bench counters (little-endian, modulo 65536).
extern __xdata uint16_t stats[STAT_COUNT];
