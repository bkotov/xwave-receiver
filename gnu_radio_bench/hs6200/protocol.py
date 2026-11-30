"""HS6200 wire fields in transmission order, starting at the address."""
import numpy as np

ADDRESS = bytes.fromhex('AD 8E 11 69 59')
WHITENING = bytes.fromhex('80 F5 3B')  # Verified prefix only.
CHANNEL_RATE = 4_000_000
SYMBOL_RATE = 2_000_000
SYNC_BITS = 56
HEADER_BITS = SYNC_BITS + 9
MAX_PAYLOAD_BYTES = 32
MAX_FRAME_BITS = HEADER_BITS + 63 * 8 + 16


def integer(bits):
    value = 0
    for bit in bits:
        value = (value << 1) | int(bit)
    return value


def crc16_bits(bits):
    crc = 0xffff
    for bit in bits:
        feedback = (crc >> 15) ^ int(bit)
        crc = (crc << 1) & 0xffff
        if feedback & 1:
            crc ^= 0x1021
    return crc


def frame_length(header):
    return HEADER_BITS + 8 * integer(header[SYNC_BITS:SYNC_BITS+6]) + 16


def parse_frame(bits):
    bits = np.asarray(bits, dtype=np.uint8)
    if len(bits) < HEADER_BITS or len(bits) != frame_length(bits):
        return None
    air = np.packbits(bits[HEADER_BITS:-16]).tobytes()
    prefix = bytes(a ^ b for a, b in zip(air, WHITENING))
    received = integer(bits[-16:])
    calculated = crc16_bits(np.r_[bits[:40], bits[SYNC_BITS:-16]])
    kind = 'Data' if air else 'ACK'
    if len(air) == 3 and prefix[:2] == b'\x61\x42':
        kind = 'Alive'
    return dict(frame_type=kind, address=np.packbits(bits[:40]).tobytes().hex(' '),
                guard=np.packbits(bits[40:56]).tobytes().hex(' '), length=len(air),
                pid=integer(bits[62:64]), no_ack=int(bits[64]),
                on_air_payload=air.hex(' '), decoded_prefix=prefix.hex(' '),
                control_bits=''.join(str(int(b)) for b in bits[56:65]),
                crc_received=f'{received:04X}', crc_calculated=f'{calculated:04X}',
                crc_ok=received == calculated, frame_bits=''.join(str(int(b)) for b in bits))
