// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The packager writes these two radio registers immediately before the image CRC.
// Firmware reads the immutable profile at startup and during register readback.
struct radio_profile {
    uint8_t channel;
    uint8_t rf_setup;
};
#define RADIO_PROFILE (*(const __code struct radio_profile *)0x67fc)
