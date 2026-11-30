// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nRF24LU1P.h"

enum { USB_DISCONNECT = 0x08 };
#define USB_DISCONNECT_US 50000u
void return_to_bootloader(void);
