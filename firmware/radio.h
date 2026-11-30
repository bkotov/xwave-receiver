// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifdef __SDCC
enum { RF_IRQ_VECTOR = 9, IEN1_RF_IRQ = 0x02, IEN0_GLOBAL = 0x80 };
extern volatile __bit rx_pending;
void radio_rx_irq(void) __interrupt (RF_IRQ_VECTOR);
#endif

void radio_init(void);
void radio_service(void);
void radio_reset_history(void);
