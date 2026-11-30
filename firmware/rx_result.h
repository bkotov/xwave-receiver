// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Outcomes from NEW_SHORT onward represent CRC-valid frames.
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
