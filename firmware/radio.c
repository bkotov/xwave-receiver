// SPDX-License-Identifier: GPL-3.0-or-later
// Radio startup and polling, including ACK turnaround on a cached short retry.
#include "radio.h"
#include "platform.h"
#include "standby.h"
#include "diagnostics.h"
#include "usb.h"
#include "radio_config.h"
#include "retry.h"

static uint8_t spi_transfer(uint8_t v) {
    uint16_t guard = 2000;
    RFRDY = 0;
    RFDAT = v;
    while (!RFRDY) {
        if (--guard == 0)
            return_to_bootloader();
    }
    return RFDAT;
}
// Assert CSN before sending the opcode. The first byte returned is STATUS.
inline uint8_t radio_begin(uint8_t command) {
    rfcsn = 0;
    return spi_transfer(command);
}

inline void radio_command(uint8_t command) {
    radio_begin(command);
    rfcsn = 1;
}

static uint8_t radio_register(uint8_t command, uint8_t value) {
    radio_begin(command);
    value = spi_transfer(value);
    rfcsn = 1;
    return value;
}

#define radio_read_register(address) radio_register((address), 0xff)
#define radio_write_register(address, value) radio_register(W_REGISTER | (address), (value))

// Fixed-width RX FIFO reads and SPI wait calibration.
static __xdata uint8_t packet[FIFO_BYTES];
enum {
    SPI_PROBE_READS = 6,
    SPI_MAX_PAD = 16,
    BAD_GUARDS_BEFORE_BACKOFF = 8,
    SPI_SLOW_READER_FLAG = 0x100,
};

static uint8_t burst_errors, use_slow_reader, burst_tail_count, spi_pad;
static uint8_t burst_start = 1;

// Keep the destination in DPTR. Use the same MOV from RFDAT as spi_transfer(),
// and begin the next SPI byte while storing the last. Preserve all registers
// used by the surrounding SDCC code. Bound each ready wait before recovery.
static void read_burst_tail(uint8_t flip) __naked {
    // clang-format off
    (void)flip;
    __asm
        push acc
        push dpl
        push dph
        push ar3
        push ar4
        push ar5
        push ar6
        push ar7
        mov r5,dpl
        mov dptr,#_packet
        mov a,_burst_start
        add a,dpl
        mov dpl,a
        clr a
        addc a,dph
        mov dph,a
        mov r6,_burst_tail_count
        mov r3,_spi_pad
        mov r7,#0xff
        clr _RFRDY
        mov _RFDAT,r7
    00001$:
        mov ar4,r3
    00005$:
        djnz r4,00005$
        mov r4,#0xff
    00003$:
        jb _RFRDY,00004$
        djnz r4,00003$
        ljmp _return_to_bootloader
    00004$:
        mov a,_RFDAT
        djnz r6,00002$
        xrl a,r5
        movx @dptr,a
        pop ar7
        pop ar6
        pop ar5
        pop ar4
        pop ar3
        pop dph
        pop dpl
        pop acc
        ret
    00002$:
        clr _RFRDY
        mov _RFDAT,r7
        xrl a,r5
        movx @dptr,a
        inc dptr
        sjmp 00001$
    __endasm;
    // clang-format on
}
static void read_burst(uint8_t flip) {
    // The first byte follows a command, unlike the pipelined remainder.
    packet[0] = spi_transfer(0xff) ^ flip;
    read_burst_tail(flip);
}
static uint8_t spi_address_test(void) {
    for (uint8_t n = 0; n < SPI_PROBE_READS; n++) {
        uint8_t pipe = n & 1;
        radio_begin(RX_ADDR_P0 + pipe);
        read_burst(pipe ? 0xff : 0);
        rfcsn = 1;
        for (uint8_t i = 0; i < sizeof(address); i++)
            if (packet[i] != address[sizeof(address) - 1 - i])
                return 0;
    }
    return 1;
}
static void select_spi_timing(void) {
    burst_tail_count = sizeof(address) - 1;
    for (spi_pad = 1; spi_pad <= SPI_MAX_PAD; spi_pad *= 2)
        if (spi_address_test())
            break;
    use_slow_reader = spi_pad > SPI_MAX_PAD;
    burst_tail_count = FIFO_BYTES - 1;
    stats[RX_SPI_SETTING] = spi_pad | (use_slow_reader ? SPI_SLOW_READER_FLAG : 0);
    stats[CPU_CLOCK_SETTING] = XWAVE_CLKCTL;
}

inline void update_spi_timing(uint8_t result) {
    if (!use_slow_reader) {
        if (result != BAD_GUARD)
            burst_errors = 0;
        else if (++burst_errors == BAD_GUARDS_BEFORE_BACKOFF) {
            burst_errors = 0;
            if (spi_pad < SPI_MAX_PAD)
                spi_pad *= 2;
            else
                use_slow_reader = 1;
            stats[RX_SPI_SETTING] = spi_pad | (use_slow_reader ? SPI_SLOW_READER_FLAG : 0);
        }
    }
}

enum {
    ACK_STATUS_POLL_LIMIT = 512,
    ACK_CE_PULSE_US = 15,
    RX_FIFO_EMPTY = 0x01,
    RX_FIFO_FULL = 0x02,
    // TX completion is checked synchronously by finish_ack.
    MASK_TX_DS = 0x20,
    MASK_MAX_RT = 0x10,
    RADIO_TX_CONFIG = PWR_UP | MASK_TX_DS | MASK_MAX_RT,
    RADIO_RX_CONFIG = RADIO_TX_CONFIG | PRIM_RX,
};

static void program_radio_address(uint8_t reg, uint8_t flip) {
    radio_begin(W_REGISTER | reg);
    for (uint8_t i = sizeof(address); i > 0; i--)
        spi_transfer(address[i - 1] ^ flip);
    rfcsn = 1;

    radio_begin(reg);
    for (uint8_t i = sizeof(address); i > 0; i--) {
        if (spi_transfer(0xff) != (address[i - 1] ^ flip))
            return_to_bootloader();
    }
    rfcsn = 1;
}

static uint8_t tx_pipe = 0xff;
static void set_ack_address(uint8_t pipe) {
    program_radio_address(TX_ADDR, pipe ? 0xff : 0);
    tx_pipe = pipe;
}
static uint8_t prepared_pid = 0xff;
static void load_ack(uint8_t pipe, uint8_t pid) {
    uint8_t flip = pipe ? 0xff : 0;
    radio_begin(W_TX_PAYLOAD);
    for (uint8_t i = 0; i < sizeof(empty_ack[pid]); i++)
        spi_transfer(empty_ack[pid][i] ^ flip);
    rfcsn = 1;
    prepared_pid = pid;
}
static void finish_ack(uint8_t pipe, uint8_t pid) {
    uint16_t tries = ACK_STATUS_POLL_LIMIT;
    uint8_t status;
    do {
        status = radio_read_register(STATUS);
    } while (!(status & (TX_DS | MAX_RT)) && --tries);
    if (status & TX_DS)
        stats[ACK_SENT]++;
    else {
        stats[ACK_FAILED]++;
        radio_command(FLUSH_TX);
    }
    radio_write_register(STATUS, TX_DS | MAX_RT);
    radio_write_register(CONFIG, RADIO_RX_CONFIG);
    // Stage this PID in standby for a possible retry. RX mode holds the TX
    // FIFO until a CRC-valid request explicitly switches the radio to PTX.
    load_ack(pipe, pid);
    rfce = 1;
}
static void send_ack(uint8_t pipe, uint8_t pid) {
    rfce = 0;
    if (pipe != tx_pipe || pid != prepared_pid) {
        if (prepared_pid != 0xff)
            radio_command(FLUSH_TX);
        if (pipe != tx_pipe)
            set_ack_address(pipe);
        load_ack(pipe, pid);
    }
    radio_write_register(CONFIG, RADIO_TX_CONFIG);
    rfce = 1;
    delay_us(ACK_CE_PULSE_US);
    rfce = 0;
    finish_ack(pipe, pid);
}

// On the Xwave's measured 702.5 us retry cadence, place a cached short ACK
// after the following copy. Each step is the same delay loop used in 0x5815.
// New requests and long reports still take the immediate path.
enum { RETRY_DELAY_STEPS = 40, RETRY_DELAY_LOOPS = 32 };
static void wait_retry_phase(void) {
    for (uint8_t step = 0; step < RETRY_DELAY_STEPS; step++)
        delay_us(RETRY_DELAY_LOOPS);
}

volatile __bit rx_pending;
static struct rx_history history;

void radio_reset_history(void) {
    history.seen = 0;
}

// SDCC installs this handler at 0x004b. The hardware clears IRCON.RFIRQ
// on entry; the foreground owns SPI, the RX_DR status bit and the HID queues.
void radio_rx_irq(void) __interrupt (RF_IRQ_VECTOR) {
    rx_pending = 1;
}

static uint8_t decode_input(uint8_t skip) {
    uint8_t result = map_long_input(packet, skip, &decoded);
    if (result == NEW_INPUT)
        note_input_activity();
    return result;
}

void radio_service(void) {
    uint8_t pipe;
    rx_pending = 0;
    uint8_t fifo_status = radio_read_register(FIFO_STATUS);
    if (fifo_status & RX_FIFO_EMPTY)
        return;
    // RX_DR can cover several arrivals. Check again after this packet, even
    // if clearing RX_DR also acknowledged an arrival during service.
    rx_pending = 1;
    if (fifo_status & RX_FIFO_FULL)
        stats[FIFO_FULL]++;
    uint8_t sent_prefix_ack = 0;
    uint8_t try_prefix_ack = link_mode == LINK_ACTIVE && cached_short && cached_bytes && history.seen && !use_slow_reader;
    if (try_prefix_ack) {
        rfce = 0;
        radio_write_register(CONFIG, RADIO_TX_CONFIG);
    }
    pipe = (radio_begin(R_RX_PAYLOAD) >> 1) & 7;
    uint8_t flip = pipe == 1 ? 0xff : 0;
    if (try_prefix_ack) {
        // The prefix ends at the previously verified short frame's CRC.
        // Keep CSN asserted and drain the remaining Nordic padding during
        // TX settling. Even at 8 MHz SPI the remaining 13+ bytes hold CE
        // high for more than the required 10 us. Only one ACK is staged.
        burst_tail_count = cached_bytes - 1;
        read_burst(flip);
        if (pipe == tx_pipe && history.pid == prepared_pid && matches_cached_bytes(packet)) {
            wait_retry_phase();
            rfce = 1;
            sent_prefix_ack = 1;
        }
        packet[cached_bytes] = spi_transfer(0xff) ^ flip;
        burst_start = cached_bytes + 1;
        burst_tail_count = FIFO_BYTES - burst_start;
        read_burst_tail(flip);
        burst_start = 1;
        rfcsn = 1;
        if (sent_prefix_ack) {
            rfce = 0;
            finish_ack(pipe, history.pid);
            stats[PREFIX_ACK]++;
        }
        burst_tail_count = FIFO_BYTES - 1;
    } else {
        if (!use_slow_reader)
            read_burst(flip);
        else
            for (uint8_t i = 0; i < FIFO_BYTES; i++)
                packet[i] = spi_transfer(0xff) ^ flip;
        rfcsn = 1;
    }
    // A retry still needs an ACK. Only a new input report reaches USB.
    uint8_t skip = 0, result = BAD_GUARD;
    uint8_t mapped_before_ack = 0;
    if (sent_prefix_ack) {
        result = REPEAT_SHORT;
        history.wants_ack = 1;
    } else if (pipe <= 1) {
        if (exact_retry(packet, history.seen)) {
            result = cached_short ? REPEAT_SHORT : REPEAT_LONG;
            history.wants_ack = 1;
        } else
            result = validate_fifo(packet, &history, &skip);
        if (result >= NEW_SHORT && link_mode != LINK_ACTIVE) {
            standby_receive_packet();
            // A real press or motion can wake the link before this packet's ACK.
            if (link_mode == WITHHOLD_ACK && result == NEW_INPUT) {
                result = decode_input(skip);
                mapped_before_ack = 1;
            }
        }
        if (history.wants_ack) {
            if (link_mode == WITHHOLD_ACK)
                withheld_acks++;
            else
                send_ack(pipe, history.pid);
            if (result != REPEAT_SHORT && result != REPEAT_LONG)
                cache_request(packet, result, skip);
        } else if (result >= NEW_SHORT)
            cached_bytes = 0;
    }
    if (try_prefix_ack && !sent_prefix_ack && (pipe > 1 || !history.wants_ack)) {
        radio_write_register(CONFIG, RADIO_RX_CONFIG);
        rfce = 1;
    }
    radio_write_register(STATUS, RX_DR);
    if (pipe > 1)
        return;
    // The radio has finished the ACK. HID mapping and counters can now run.
    update_spi_timing(result);
    if (result == BAD_GUARD) {
        stats[REJECT_PREFIX] = ((uint16_t)packet[0] << 8) | packet[1];
        stats[REJECT_PIPE_BYTE] =
            ((uint16_t)(pipe | (use_slow_reader ? 0x80 : 0)) << 8) | packet[2];
    }
    if (result == NEW_INPUT && !mapped_before_ack)
        result = decode_input(skip);
    stats[RADIO_HITS]++;
    stats[PARSE_BASE + result]++;
    if (result >= NEW_SHORT) {
        if (history.wants_ack) {
            stats[ACK_REQUEST]++;
        } else
            stats[NO_ACK_REQUEST]++;
    }
    if (result == NEW_INPUT)
        usb_queue_input();
}

inline void verify_rx_configuration(void) {
    if (radio_read_register(CONFIG) != RADIO_RX_CONFIG || radio_read_register(EN_AA) != 0 ||
        radio_read_register(RF_CH) != RADIO_PROFILE.channel ||
        radio_read_register(RF_SETUP) != RADIO_PROFILE.rf_setup || radio_read_register(SETUP_AW) != AW_5 ||
        radio_read_register(EN_RXADDR) != (ENRX_P0 | ENRX_P1) ||
        radio_read_register(RX_PW_P0) != FIFO_BYTES || radio_read_register(RX_PW_P1) != FIFO_BYTES)
        return_to_bootloader();
}

void radio_init(void) {
    rfcon = 6;
    rfctl = 0x10;
    rfce = 0;
    rfcsn = 1;
    radio_write_register(EN_AA, 0);
    radio_write_register(EN_RXADDR, ENRX_P0 | ENRX_P1);
    radio_write_register(CONFIG, RADIO_RX_CONFIG);
    radio_write_register(RF_SETUP, RADIO_PROFILE.rf_setup);
    radio_write_register(RF_CH, RADIO_PROFILE.channel);
    radio_write_register(SETUP_AW, AW_5);
    radio_write_register(DYNPD, 0);
    radio_write_register(FEATURE, 0);
    init_xwave_link();
    radio_write_register(SETUP_RETR, 0);
    if (radio_read_register(SETUP_RETR) != 0)
        return_to_bootloader();
    set_ack_address(0);
    radio_command(FLUSH_TX);
    radio_write_register(STATUS, TX_DS | MAX_RT);
    // Pipe 1 matches the same keyboard address with inverted polarity.
    program_radio_address(RX_ADDR_P0, 0);
    program_radio_address(RX_ADDR_P0 + 1, 0xff);
    select_spi_timing();
    radio_write_register(RX_PW_P0, FIFO_BYTES);
    radio_write_register(RX_PW_P1, FIFO_BYTES);
    verify_rx_configuration();
    radio_command(FLUSH_RX);
    radio_write_register(STATUS, RX_DR);
}
