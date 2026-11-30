"""macOS HID transport for the C-U0007 bootloader."""
from contextlib import contextmanager
import ctypes
import struct
import time

import hid
from application import Bootloader
from management import open_runtime, request_bootloader


def reboot(boot):
    try:
        boot.write(b'\0\x70'+bytes(31))
    except OSError:
        pass


def paths(pid):
    return {d["path"] for d in hid.enumerate(0x046d, pid)
            if pid == 0xaaaa or (d["usage_page"] == 0xff00 and d["interface_number"] == 2)}


def open_one(pid, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        matches = paths(pid)
        if len(matches) > 1:
            raise RuntimeError("Ambiguous receiver identity")
        if matches:
            dev = hid.device()
            dev.open_path(matches.pop())
            return dev
        time.sleep(0.2)
    raise TimeoutError(f"USB device 046d:{pid:04x} unavailable")


def query(dev, command, addr=0, size=0):
    if command not in (0x80, 0x90, 0x40, 0x10):
        raise ValueError("Unsupported query")
    if command == 0x10 and (size != 16 or not 0 <= addr <= 0x67f0):
        raise ValueError("Outside application")
    request = struct.pack(">BHB", command, addr, size).ljust(32, b'\0')
    if dev.write(b'\0' + request) != 33:
        raise IOError("Incomplete HID write")
    packet = bytes(dev.read(32, 2000))
    if len(packet) != 32 or packet[0] != command or packet[3] > 28:
        raise IOError(f"Unexpected response to {command:#04x}: length {len(packet)}, status {packet[:1].hex()}")
    if command == 0x10 and (int.from_bytes(packet[1:3], "big") != addr or packet[3] != size):
        raise IOError("Readback offset or length mismatch")
    return packet[4:4+packet[3]]


def stock_version():
    native = ctypes.CDLL(hid.__file__)
    native.hid_darwin_set_open_exclusive(0)
    if native.hid_darwin_get_open_exclusive():
        raise RuntimeError("Shared-access mode unavailable")
    paths = {d["path"] for d in hid.enumerate(0x046d, 0xc52b)
             if d["interface_number"] == 2 and d["usage_page"] == 0xff00}
    if len(paths) != 1:
        raise RuntimeError(f"Expected one receiver management interface, found {len(paths)}")
    dev = hid.device()
    dev.open_path(paths.pop())
    try:
        def read_register(reg, index=0):
            prefix = bytes([0x10, 0xff, 0x81, reg])
            if dev.write(prefix + bytes([index, 0, 0])) != 7:
                raise IOError("Incomplete HID++ request")
            deadline = time.monotonic() + 2
            while time.monotonic() < deadline:
                packet = bytes(dev.read(32, 100))
                if len(packet) == 7 and packet[:4] == prefix:
                    if reg != 0xf1 or packet[4] == index:
                        return packet[4:]
            raise TimeoutError(f"No reply for register {reg:#04x}, index {index}")
        version = read_register(0xf1, 1)
        build = read_register(0xf1, 2)
        boot = read_register(0xf1, 4)
        return {"firmware": f"RQR{version[1]:02X}.{version[2]:02X}_B{build[1]:02X}{build[2]:02X}",
                "bootloader_minor": f"{boot[1]:02X}", "bootloader_build": f"{boot[2]:04X}"}
    finally:
        dev.close()


@contextmanager
def connect_bootloader():
    with open_runtime() as runtime:
        boot_paths = paths(0xaaaa)
        stock_paths = paths(0xc52b)
        if len(stock_paths) + len(boot_paths) + int(runtime is not None) != 1:
            raise RuntimeError("Connect exactly one supported receiver")
        if runtime is not None:
            request_bootloader(runtime)
        elif stock_paths:
            info = stock_version()
            if (info["firmware"], info["bootloader_minor"], info["bootloader_build"]) != (
                    "RQR12.10_B0032", "02", "0015"):
                raise RuntimeError("Unsupported stock firmware or bootloader")
            stock = open_one(0xc52b, 2)
            try:
                try:
                    written = stock.write(bytes.fromhex("10ff80f0494350"))
                except OSError:
                    pass  # A reset can detach the HID interface during this transfer.
                else:
                    if written != 7:
                        raise IOError("Incomplete stock bootloader entry command")
            finally:
                stock.close()
    boot = open_one(0xaaaa, 12)
    try:
        yield Bootloader(boot, query)
    finally:
        boot.close()
