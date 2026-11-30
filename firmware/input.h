// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The RX pipes have already matched the owner's address and normalized polarity.
#include <stdint.h>
#include "rx_result.h"
#include "input_crc.h"
#include "hid_map.h"

// The Nordic returns a fixed-width payload on both address-filtered pipes.
enum { FIFO_BYTES = 22, XWAVE_SHORT_BYTES = 3 };
static const uint8_t address[HS6200_ADDRESS_BYTES] = {0xad, 0x8e, 0x11, 0x69, 0x59};
#define XWAVE_GUARD (address[HS6200_ADDRESS_BYTES - 1])

struct rx_history {
    uint16_t crc;
    uint8_t pid, seen, wants_ack;
};

static FIFO_RAM uint16_t control_crc[2][HS6200_FLAGS_MASK + 1];
static FIFO_RAM uint8_t empty_ack[HS6200_PID_COUNT][HS6200_ACK_FIFO_BYTES];

static void init_xwave_link(void) {
    uint16_t address_crc = hs6200_address_crc(address);

    // RX starts from the CRC after address and control. TX only needs the
    // four empty replies. Prepare both before enabling the receive pipes for traffic.
    for (uint8_t pid = 0; pid < HS6200_PID_COUNT; pid++) {
        hs6200_encode_empty_ack(empty_ack[pid], XWAVE_GUARD, address_crc, pid);
        for (uint8_t no_ack = 0; no_ack <= 1; no_ack++) {
            uint16_t short_control = hs6200_control(XWAVE_SHORT_BYTES, pid, no_ack);
            uint16_t long_control = hs6200_control(XWAVE_INPUT_BYTES, pid, no_ack);
            uint8_t flags = short_control & HS6200_FLAGS_MASK;
            control_crc[0][flags] = hs6200_control_crc(address_crc, short_control);
            control_crc[1][flags] = hs6200_control_crc(address_crc, long_control);
        }
    }
}

// NEW_INPUT here means a new valid long frame, pending HID type decoding.
static uint8_t validate_fifo(const FIFO_RAM uint8_t *fifo, struct rx_history STATE_RAM *history,
                             uint8_t STATE_RAM *alignment) {
    uint8_t length, pid, skip, offset;
    uint16_t control, crc, received;
    history->wants_ack = 0;
    control = hs6200_read_control(fifo, XWAVE_GUARD, alignment);
    if (control == HS6200_INVALID_CONTROL)
        return BAD_GUARD;
    skip = *alignment;
    offset = skip ? 2 : 3;
    length = control >> HS6200_LENGTH_SHIFT;
    if (length != XWAVE_SHORT_BYTES && length != XWAVE_INPUT_BYTES)
        return BAD_LENGTH;
    crc = control_crc[length == XWAVE_INPUT_BYTES][control & HS6200_FLAGS_MASK];
    crc = payload_crc(fifo + offset, length, skip, crc);
    offset += length;
    received = ((uint16_t)fifo[offset] << 8) | fifo[offset + 1];
    if (!skip)
        received = (received << 1) | (fifo[offset + 2] >> 7);
    if (crc != received)
        return length == XWAVE_SHORT_BYTES ? BAD_SHORT_CRC : BAD_INPUT_CRC;
    history->wants_ack = !(control & HS6200_NO_ACK);
    pid = (control >> HS6200_PID_SHIFT) & (HS6200_PID_COUNT - 1);
    if (history->seen && history->crc == crc && history->pid == pid)
        return length == XWAVE_SHORT_BYTES ? REPEAT_SHORT : REPEAT_LONG;
    history->seen = 1;
    history->crc = crc;
    history->pid = pid;
    return length == XWAVE_INPUT_BYTES ? NEW_INPUT : NEW_SHORT;
}

static uint8_t map_long_input(const FIFO_RAM uint8_t *fifo, uint8_t skip,
                              struct xwave_hid_reports *hid) {
    static const uint8_t mask[] = {0x80, 0xf5, 0x3b, 0x0d, 0x6d, 0x2a, 0xf9, 0xbc, 0x51, 0x8e};
    FIFO_RAM uint8_t payload[XWAVE_INPUT_BYTES];
    uint8_t i, offset = skip ? 2 : 3;
    for (i = 0; i < sizeof(mask); i++) {
        uint8_t v = hs6200_fifo_byte(fifo, offset + i, skip);
        payload[i] = v ^ mask[i];
    }
    // The two-byte Consumer usage was verified separately from the prefix.
    payload[XWAVE_CONSUMER] = hs6200_fifo_byte(fifo, offset + XWAVE_CONSUMER, skip) ^ 0x65;
    payload[XWAVE_CONSUMER + 1] = hs6200_fifo_byte(fifo, offset + XWAVE_CONSUMER + 1, skip) ^ 0xd0;
    return xwave_map_input(payload, XWAVE_INPUT_BYTES, hid) ? NEW_INPUT : OTHER_LONG;
}
