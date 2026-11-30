# Xwave radio and USB protocol

## On-air frame

The Xwave keyboard uses 2 Mbit/s GFSK. Fields are transmitted most significant bit first. The receiver matches address `AD 8E 11 69 59` on the configured carrier.

| Field | Bits | Value or interpretation |
| --- | ---: | --- |
| Preamble | 8 | Alternating bits, `AA` for this address |
| Address | 40 | `AD 8E 11 69 59` |
| Guard | 16 | Last address byte repeated twice, `59 59` |
| Length | 6 | Payload size in bytes |
| PID | 2 | Packet identifier, retained across retries |
| NO_ACK | 1 | Zero requests a reply |
| Payload | 8 × length | On-air application bytes |
| CRC | 16 | Polynomial `0x1021`, initial `0xFFFF`, no reflection or final XOR |

The CRC covers the address, all nine control bits and the on-air payload. The guard, preamble and final FIFO padding are excluded. For an empty ACK, length is zero, PID equals the request PID and NO_ACK is one. For PIDs 0 through 3 the ACK CRCs are `219A`, `01D8`, `611E` and `415C`.

## Application payloads

The firmware accepts three-byte link packets and sixteen-byte input packets. It validates the on-air CRC before decoding fields. Byte offsets below start at zero. To decode an input report, XOR offsets 0–9 with `80 F5 3B 0D 6D 2A F9 BC 51 8E`, and offsets 13–14 with `65 D0`.

| Offset | Decoded input field |
| --- | --- |
| 0–1 | `61 32` identifies an input report |
| 2 | Mouse buttons in bits 0 and 1 (left and right) |
| 3–4 | Signed 8-bit relative X and Y. Positive is right or down. |
| 5 | Signed vertical wheel delta. A two-finger swipe toward the top edge gives +1 steps, toward the bottom edge −1. |
| 6 | USB keyboard modifier bitmap |
| 7–9 | Three USB keyboard usage slots, zero for unused slots |
| 13–14 | Little-endian USB Consumer usage, zero on release |

Offsets 10–12 and 15 do not contribute to USB reports. Keyboard input is sent as an eight-byte boot report. In report protocol the mouse sends four bytes: buttons, X, Y and vertical wheel. Boot protocol uses the first three bytes. Consumer Control sends a two-byte usage with a descriptor maximum of `0x0223`. The receiver preserves key, button and Consumer releases and suppresses repeat delivery of the same RF request. A new PID can carry an identical pointer delta and moves the pointer again.

The alive payload decodes to `61 42 CH`, where `CH` is the current RF channel in MHz above 2400. XOR the third on-air payload byte with `0x3B` to recover `CH`. At 2449 MHz, for example, `E1 B7 0A` decodes to `61 42 31`. The channel byte `0x31` is 49 decimal, giving 2400 + 49 = 2449 MHz.

A second short report observed at 2449 MHz, `E1 BF 0A`, decodes to `61 4A 31`. Its final byte matches the channel at that frequency. The purpose of the `61 4A` report is unknown. Neither short report generates a USB input event.

## Standby

While active, the receiver replies to valid supported packets that request an ACK, including alive packets and retries. A new input updates the USB state. A retry of the preceding PID and CRC can receive another ACK without repeating the USB input.

After 120 seconds of inactivity with all controls released, the receiver suppresses ACKs. Valid traffic restarts a 250 ms quiet timer. New input activity can reactivate the link during this interval. Once the channel has been quiet for 250 ms, the receiver clears retry history and the next valid supported packet wakes the link. Timing uses USB start-of-frame ticks. USB stays configured throughout standby.

## USB management

The Consumer Control interface exposes an eight-byte vendor Feature report. A GET_REPORT returns `58 57 01` (ASCII XW and version 1), the current link mode and four reserved bytes set to zero. Modes 0, 1 and 2 mean active, withholding ACKs and listening for wake. SET_REPORT with `58 57 42 4F 4F 54 01 00` enters the Logitech bootloader. HIDAPI callers prefix the data with report ID zero.
