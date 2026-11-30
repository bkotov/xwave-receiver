// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "hid_reports.h"

// One foreground producer fills this buffer before calling usb_queue_input.
extern __xdata struct xwave_hid_reports decoded;
extern uint8_t usb_configured, boot_requested;
void usb_attach(void);
void usb_poll(void);
void usb_queue_input(void);
