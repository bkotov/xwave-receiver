// SPDX-License-Identifier: GPL-3.0-or-later
#include "standby.h"
#include "radio.h"
#include "usb.h"

uint8_t link_mode;
static uint8_t controls_held;
static __xdata uint32_t standby_ticks;
__xdata uint16_t withheld_acks;
__xdata uint8_t standby_entries, wake_count;

void standby_reset(void) {
    controls_held = 0;
    link_mode = LINK_ACTIVE;
    standby_ticks = 0;
}

static void activate_link(void) {
    if (link_mode != LINK_ACTIVE)
        wake_count++;
    link_mode = LINK_ACTIVE;
    standby_ticks = 0;
}

// Called for a validated packet while waiting for radio silence or for wake.
void standby_receive_packet(void) {
    if (link_mode == LISTEN_FOR_WAKE)
        activate_link();
    else if (link_mode == WITHHOLD_ACK)
        standby_ticks = 0;
}

void standby_tick(void) {
    if (link_mode == LINK_ACTIVE && !controls_held) {
        if (++standby_ticks == INPUT_IDLE_MS) {
            standby_entries++;
            standby_ticks = 0;
            link_mode = WITHHOLD_ACK;
        }
    } else if (link_mode == WITHHOLD_ACK && ++standby_ticks == RADIO_QUIET_MS) {
        link_mode = LISTEN_FOR_WAKE;
        radio_reset_history(); // The next burst may reuse the same PID and CRC.
    }
}

static uint8_t input_held(void) {
    return decoded.keyboard[0] | decoded.keyboard[2] | decoded.keyboard[3] |
           decoded.keyboard[4] | decoded.mouse[0] | decoded.consumer[0] | decoded.consumer[1];
}

void note_input_activity(void) {
    uint8_t held = input_held();
    if (held || controls_held || decoded.mouse[1] || decoded.mouse[2] || decoded.mouse[3])
        activate_link();
    controls_held = held;
}
