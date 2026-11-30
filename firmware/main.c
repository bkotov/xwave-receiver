// SPDX-License-Identifier: GPL-3.0-or-later
// C-U0007 receiver application for the Logitech BOT01.02 bootloader.
#include "platform.h"
#include "usb.h"
#include "radio.h"

enum { POLLS_PER_WATCHDOG_RELOAD = 128, POLL_DELAY_US = 4, BOOT_STATUS_DELAY_US = 10000 };

inline void reload_watchdog(void) {
    REGXH = 0xff;
    REGXL = 0xff;
    REGXC = 8;
}

static __code const uint8_t marker[] = "Enter ICP";
static void arm_bootloader_return(void) {
    for (uint8_t i = 0; i < sizeof(marker); ++i) {
        AESIA1 = i;
        AESIV = marker[i];
    }
}

void return_to_bootloader(void) {
    ien0 = 0;
    ien1 = 0;
    rfce = 0;
    rfcsn = 1;
    usbcs |= USB_DISCONNECT;
    delay_us(USB_DISCONNECT_US);
    arm_bootloader_return();
    __asm ljmp 0x7400 __endasm;
}

void main(void) {
    ien0 = 0;
    arm_bootloader_return();
    reload_watchdog();

    radio_init();
    usb_attach();
    RFIRQ = 0;
    ien1 = IEN1_RF_IRQ;
    ien0 = IEN0_GLOBAL;
    rfce = 1;

    for (;;) {
        reload_watchdog();
        for (uint8_t poll = 0; poll < POLLS_PER_WATCHDOG_RELOAD; poll++) {
            if (rx_pending && usb_configured)
                radio_service();
            usb_poll();
            if (boot_requested) {
                delay_us(BOOT_STATUS_DELAY_US);
                return_to_bootloader();
            }
            delay_us(POLL_DELAY_US);
        }
    }
}
