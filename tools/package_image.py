"""Package a small SDCC Intel HEX file for the BOT01.02 application range."""
import argparse
import binascii
import hashlib
from pathlib import Path
from application import SIZE


# RF_SETUP bits 3 and 2:1 select the 2 Mbps data rate and TX output power.
RF_SETUP_BY_DBM = {-18: 0x08, -12: 0x0a, -6: 0x0c, 0: 0x0e}
PROFILE_OFFSET = SIZE - 4


def package(raw, channel_mhz=2449, tx_power_dbm=0):
    if channel_mhz not in range(2400, 2526) or tx_power_dbm not in RF_SETUP_BY_DBM:
        raise ValueError("Unsupported radio profile")
    image = bytearray([255]) * SIZE
    seen = set()
    eof = False
    for line in raw.splitlines():
        if eof or not line.startswith(':'):
            raise ValueError('unexpected Intel HEX data')
        row = bytes.fromhex(line[1:])
        if len(row) < 5 or len(row) != row[0] + 5 or sum(row) & 255:
            raise ValueError('Intel HEX record checksum/length')
        offset = int.from_bytes(row[1:3], 'big')
        if row[3] == 1 and offset == row[0] == 0:
            eof = True
            continue
        if row[3] != 0 or offset + row[0] > PROFILE_OFFSET:
            raise ValueError('outside application code area')
        for i, value in enumerate(row[4:-1], offset):
            if i in seen:
                raise ValueError('overlapping data')
            seen.add(i)
            image[i] = value
    if not eof or image[0] != 2 or int.from_bytes(image[1:3], 'big') not in seen:
        raise ValueError('invalid reset vector or EOF')
    image[PROFILE_OFFSET:-2] = bytes((channel_mhz - 2400, RF_SETUP_BY_DBM[tx_power_dbm]))
    image[-2:] = binascii.crc_hqx(image[:-2], 0xffff).to_bytes(2, 'big')
    return image


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("hex_file", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--channel-mhz", type=int, default=2449)
    parser.add_argument("--tx-power-dbm", type=int, choices=RF_SETUP_BY_DBM, default=0)
    args = parser.parse_args()
    image = package(args.hex_file.read_text(), args.channel_mhz, args.tx_power_dbm)
    args.output.write_bytes(image)
    print('CRC', image[-2:].hex(), 'SHA-256', hashlib.sha256(image).hexdigest())
