"""Application image validation and programming for the C-U0007 bootloader."""
import binascii
import hashlib
from pathlib import Path
import struct

RECOVERY = Path(__file__).resolve().parent / "recovery"
SIZE = 0x6800
PAGE = 512
STOCK = "aeda60a060898692cf41a11577461f80a78ed993545ad4ef744e2f7a6cd9d5ae"


def stock_image():
    data = (RECOVERY / "RQR12.10_B0032.bin").read_bytes()
    if (len(data) != SIZE or hashlib.sha256(data).hexdigest() != STOCK or
        binascii.crc_hqx(data[:-2], 0xffff) != int.from_bytes(data[-2:], 'big')):
        raise ValueError('Image validation failed')
    return data


def program(target, data):
    for addr in range(0, SIZE, PAGE):
        target.erase(addr)
    for addr in range(0, SIZE, 16):
        start = max(1, addr)
        chunk = data[start:addr+16]
        if any(x != 255 for x in chunk):
            target.write(start, chunk)
    if target.read() != b'\xff' + data[1:]:
        raise IOError('Readback mismatch before finalizing; stay in bootloader')
    target.write(0, data[:1])
    if target.read() != data:
        raise IOError('Final readback mismatch; stay in bootloader')


class Simulated:
    def __init__(self, initial):
        self.memory = bytearray(initial)
    def erase(self, addr):
        assert addr % PAGE == 0 and 0 <= addr <= SIZE-PAGE
        self.memory[addr:addr+PAGE] = bytes([255])*PAGE
    def write(self, addr, chunk):
        assert chunk and 0 <= addr < SIZE and addr+len(chunk) <= SIZE
        assert addr//16 == (addr+len(chunk)-1)//16 and len(chunk)<=16
        assert all(x == 255 for x in self.memory[addr:addr+len(chunk)])
        self.memory[addr:addr+len(chunk)] = chunk
    def read(self):
        return bytes(self.memory)


class Bootloader:
    def __init__(self, device, query):
        self.device = device
        self.query = query
        if (query(device, 0x90).rstrip(b'\0') != b'BOT01.02_B0015' or
            query(device, 0x40).rstrip(b'\0') != b'nRF24LU1+ rev. A' or
            struct.unpack('>HHH', query(device, 0x80)) != (0, SIZE-1, PAGE)):
            raise ValueError('Unexpected hardware, bootloader or application range')
    def command(self, op, addr, payload):
        req = struct.pack('>BHB', op, addr, len(payload)) + payload
        if self.device.write(b'\0'+req.ljust(32,b'\0')) != 33:
            raise IOError('Incomplete USB request')
        reply = bytes(self.device.read(32, 10000))
        if len(reply)!=32 or reply[0]!=op:
            raise IOError(f'Bootloader rejected operation at {addr:#06x}: {reply[:1].hex()}')
    def erase(self, addr):
        if addr % PAGE or not 0 <= addr <= SIZE-PAGE:
            raise ValueError('Invalid erase address')
        self.command(0x30, addr, bytes(1))
    def write(self, addr, chunk):
        if not 1 <= len(chunk) <= 16 or not 0 <= addr <= SIZE-len(chunk):
            raise ValueError('Invalid application write')
        self.command(0x20, addr, chunk)
    def read(self):
        return b''.join(self.query(self.device,0x10,i,16) for i in range(0,SIZE,16))
