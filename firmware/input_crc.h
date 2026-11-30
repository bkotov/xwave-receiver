// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "hs6200.h"

// Advance the CRC from the end of the control field through the on-air payload.
// start points at the first payload byte or, for a full guard, one bit before it.
// Radio validation calls this only for the nonempty supported payload lengths.
#ifdef __SDCC
__sfr __at (0x92) crc_dps;
__sfr __at (0x84) crc_dpl1;
__sfr __at (0x85) crc_dph1;

static uint16_t payload_crc(const FIFO_RAM uint8_t *start, uint8_t length,
                            uint8_t alignment, uint16_t seed) __naked {
    (void)start; (void)length; (void)alignment; (void)seed;
    __asm
        push _crc_dpl1
        push _crc_dph1
        push ar3
        push ar4
        push ar5
        push ar7
        mov r7,_payload_crc_PARM_2
        mov r4,_payload_crc_PARM_4
        mov r5,(_payload_crc_PARM_4 + 1)
        mov a,_payload_crc_PARM_3
        jnz 00002$
        // The first raw byte has one preceding bit. Undo that bit in the
        // seed so that feeding the whole byte contributes seven payload bits.
        // Inverse CCITT step: shift the seed right with that bit as carry;
        // if the old LSB was set, XOR 0x8810 (the reversed step for 0x1021).
        movx a,@dptr
        mov c,acc.7
        mov a,r5
        rrc a
        mov r5,a
        mov a,r4
        rrc a
        mov r4,a
        jnc 00002$
        xrl a,#0x10
        mov r4,a
        mov a,r5
        xrl a,#0x88
        mov r5,a
    00002$:
        movx a,@dptr
        inc dptr
        mov _crc_dps,#1
        // DPTR0 walks the FIFO. DPTR1 reads the lookup table in flash.
        // next_crc = (crc_low << 8) ^ table[byte ^ crc_high].
        xrl a,r5
        mov r3,a
        mov dptr,#crc_ccitt_hi
        movc a,@a+dptr
        xrl a,r4
        mov r5,a
        mov a,r3
        mov dptr,#crc_ccitt_lo
        movc a,@a+dptr
        mov r4,a
        mov _crc_dps,#0
        djnz r7,00002$
        mov a,_payload_crc_PARM_3
        jnz 00003$
        // The outstanding payload bit is the MSB of the next FIFO byte.
        movx a,@dptr
        xrl a,r5
        mov r3,a
        mov a,r4
        add a,r4
        mov r4,a
        mov a,r5
        rlc a
        mov r5,a
        mov a,r3
        jnb acc.7,00003$
        mov a,r4
        xrl a,#0x21
        mov r4,a
        mov a,r5
        xrl a,#0x10
        mov r5,a
    00003$:
        mov dpl,r4
        mov dph,r5
        pop ar7
        pop ar5
        pop ar4
        pop ar3
        pop _crc_dph1
        pop _crc_dpl1
        ret

        // Emit the high and low halves of CRC-16/CCITT at assembly time.
        .macro CCITT_TABLE shift
        crc_index = 0
        .rept 256
            crc_value = crc_index << 8
            .rept 8
                .ifne (crc_value & 0x8000)
                    crc_value = ((crc_value << 1) ^ 0x1021) & 0xffff
                .else
                    crc_value = (crc_value << 1) & 0xffff
                .endif
            .endm
            .db (crc_value >> shift) & 0xff
            crc_index = crc_index + 1
        .endm
        .endm
    crc_ccitt_hi:
        CCITT_TABLE 8
    crc_ccitt_lo:
        CCITT_TABLE 0
        .mdelete CCITT_TABLE
    __endasm;
}
#else
static uint16_t payload_crc(const uint8_t *start, uint8_t length,
                            uint8_t alignment, uint16_t crc) {
    for (uint8_t i = 0; i < length; i++)
        crc = hs6200_crc_bits(crc, hs6200_fifo_byte(start, i, alignment), 0x80);
    return crc;
}
#endif
