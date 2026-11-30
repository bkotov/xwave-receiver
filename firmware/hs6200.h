// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

// HS6200 enhanced packet format as used by the Xwave link, MSB first.
// After the address: guard (16), length (6), PID (2), NO_ACK (1), payload, CRC (16).
enum {
    HS6200_ADDRESS_BYTES = 5,
    HS6200_ACK_FIFO_BYTES = 6,
    HS6200_PID_COUNT = 4,
    HS6200_LENGTH_SHIFT = 3,
    HS6200_PID_SHIFT = 1,
    HS6200_NO_ACK = 1,
    HS6200_FLAGS_MASK = 7
};

#ifdef __SDCC
#define FIFO_RAM __xdata
#define STATE_RAM __data
#else
#define FIFO_RAM
#define STATE_RAM
#endif

// Feed bits from first_mask down to bit zero. Guard and padding are outside the CRC.
static uint16_t hs6200_crc_bits(uint16_t crc, uint16_t bits, uint16_t first_mask) {
    for (uint16_t mask = first_mask; mask; mask >>= 1) {
        uint8_t feedback = (crc >> 15) ^ ((bits & mask) != 0);
        crc <<= 1;
        if (feedback)
            crc ^= 0x1021;
    }
    return crc;
}

static uint16_t hs6200_address_crc(const uint8_t address[HS6200_ADDRESS_BYTES]) {
    uint16_t crc = 0xffff;
    for (uint8_t i = 0; i < HS6200_ADDRESS_BYTES; i++)
        crc = hs6200_crc_bits(crc, address[i], 0x80);
    return crc;
}

static uint16_t hs6200_control(uint8_t length, uint8_t pid, uint8_t no_ack) {
    return ((uint16_t)length << HS6200_LENGTH_SHIFT) | (pid << HS6200_PID_SHIFT) | no_ack;
}

static uint16_t hs6200_control_crc(uint16_t address_crc, uint16_t control) {
    return hs6200_crc_bits(address_crc, control, 0x100); // all nine control bits
}

// The Nordic supplies the preamble and address. Pack only the FIFO suffix.
// An empty reply sets NO_ACK. The last seven FIFO bits are padding.
static void hs6200_encode_empty_ack(uint8_t FIFO_RAM *out, uint8_t guard,
                                    uint16_t address_crc, uint8_t pid) {
    uint16_t control = hs6200_control(0, pid, HS6200_NO_ACK);
    uint16_t crc = hs6200_control_crc(address_crc, control);
    out[0] = guard;
    out[1] = guard;
    out[2] = control >> 1;
    out[3] = ((control & 1) << 7) | (crc >> 9);
    out[4] = crc >> 1;
    out[5] = (crc & 1) << 7;
}

// The Nordic can start its FIFO at either captured alignment. In the second
// alignment only the low seven bits of the second guard byte remain.
enum { ALIGN_FULL_GUARD = 0, ALIGN_SKIP_NINE_BITS = 9 };
#define HS6200_INVALID_CONTROL 0xffffu
static uint16_t hs6200_read_control(const FIFO_RAM uint8_t *fifo, uint8_t guard,
                                    uint8_t STATE_RAM *alignment) {
    if (fifo[0] == guard && fifo[1] == guard) {
        *alignment = ALIGN_FULL_GUARD;
        return ((uint16_t)fifo[2] << 1) | (fifo[3] >> 7);
    }
    if ((fifo[0] >> 1) == (guard & 0x7f)) {
        *alignment = ALIGN_SKIP_NINE_BITS;
        return ((uint16_t)(fifo[0] & 1) << 8) | fifo[1];
    }
    return HS6200_INVALID_CONTROL;
}

// A full guard leaves payload/CRC bytes one bit off the Nordic byte boundary.
static inline uint8_t hs6200_fifo_byte(const FIFO_RAM uint8_t *fifo, uint8_t offset,
                                       uint8_t alignment) {
    uint8_t value = fifo[offset];
    if (alignment == ALIGN_FULL_GUARD)
        value = (value << 1) | (fifo[offset + 1] >> 7);
    return value;
}
