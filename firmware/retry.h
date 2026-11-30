// SPDX-License-Identifier: GPL-3.0-or-later
// Cache only validated ACK-requesting frames. Compare through the last CRC
// bit, ignoring the unused bits at the end of the fixed Nordic payload.
#include <string.h>
#include "input.h"

#ifdef __SDCC
#define RETRY_RAM __idata
#else
#define RETRY_RAM
#endif
static RETRY_RAM uint8_t previous_frame[FIFO_BYTES];
static uint8_t cached_bytes, tail_mask, cached_short;
// Radio polling calls this only with a nonempty cache. DPTR addresses the
// received FIFO in XDATA, R0 walks the saved bytes in IDATA. Leave SDCC's
// working registers intact and return the comparison in DPL.
#ifdef __SDCC
static uint8_t matches_cached_bytes(const FIFO_RAM uint8_t *packet) __naked {
    (void)packet;
    __asm
        push ar0
        push ar7
        mov r0,#_previous_frame
        mov r7,_cached_bytes
        dec r7
        mov a,r7
        jz 00002$
    00001$:
        movx a,@dptr
        xrl a,@r0
        jnz 00003$
        inc dptr
        inc r0
        djnz r7,00001$
    00002$:
        movx a,@dptr
        xrl a,@r0
        anl a,_tail_mask
        jnz 00003$
        mov dpl,#1
        sjmp 00004$
    00003$:
        mov dpl,#0
    00004$:
        pop ar7
        pop ar0
        ret
    __endasm;
}
#else
static uint8_t matches_cached_bytes(const FIFO_RAM uint8_t *packet) {
    uint8_t last = cached_bytes - 1;
    return !memcmp(packet, previous_frame, last) &&
           !((packet[last] ^ previous_frame[last]) & tail_mask);
}
#endif

static uint8_t exact_retry(const FIFO_RAM uint8_t *packet, uint8_t seen) {
    return cached_bytes && seen && matches_cached_bytes(packet);
}
static void cache_request(const FIFO_RAM uint8_t *packet, uint8_t result, uint8_t skip) {
    cached_short = result == NEW_SHORT; // Only new ACK-requesting frames reach this cache.
    uint8_t payload_bytes = cached_short ? XWAVE_SHORT_BYTES : XWAVE_INPUT_BYTES;
    cached_bytes = HS6200_ACK_FIFO_BYTES + payload_bytes - (skip ? 2 : 0);
    tail_mask = skip ? 0xff : 0x80;
    memcpy(previous_frame, packet, cached_bytes);
}
