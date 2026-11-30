// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The diagnostic feature report uses this ordering. NEW_SHORT is the first
// CRC-valid outcome. Each FIFO read increments exactly one outcome counter.
enum rx_result {
    BAD_GUARD,
    BAD_LENGTH,
    BAD_SHORT_CRC,
    BAD_INPUT_CRC,
    NEW_SHORT,
    REPEAT_SHORT,
    OTHER_LONG,
    REPEAT_LONG,
    NEW_INPUT
};
