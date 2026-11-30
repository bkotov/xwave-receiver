// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

// USB start-of-frame ticks supply the millisecond time base.
#define INPUT_IDLE_MS 120000UL
enum { RADIO_QUIET_MS = 250 };
enum standby_mode { LINK_ACTIVE, WITHHOLD_ACK, LISTEN_FOR_WAKE };

extern uint8_t link_mode;

void standby_reset(void);
void standby_tick(void);
void standby_receive_packet(void);
void note_input_activity(void);
