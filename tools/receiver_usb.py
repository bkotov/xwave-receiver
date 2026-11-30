"""HIDAPI transport for the C-U0007 bootloader."""
from contextlib import contextmanager
import ctypes
import struct
import sys
import time

import hid
from application import Bootloader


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


@contextmanager
def open_runtime():
    entries = [d for d in hid.enumerate(0x1915, 0x0102)
               if (d["usage_page"], d["usage"]) == (0x0c, 1)]
    if len(entries) > 1:
        raise RuntimeError("More than one receiver is connected")
    if not entries or entries[0]["release_number"] not in (0x5828, 0x5829, 0x5830):
        yield None
        return
    dev = hid.device()
    dev.open_path(entries[0]["path"])
    try:
        yield dev
    finally:
        dev.close()


def enter_xwave_bootloader(dev):
    report = bytes(dev.get_feature_report(0, 9))
    if report.startswith(b"\x00"):
        report = report[1:]
    if len(report) != 8 or report[:3] != b"XW\x01" or report[3] > 2:
        raise RuntimeError("Unrecognized receiver management report")
    written = dev.send_feature_report(b"\x00XWBOOT\x01\x00")
    if written != 9:
        raise IOError("Incomplete bootloader command")


def stock_version_field(dev, index):
    prefix = bytes([0x10, 0xff, 0x81, 0xf1, index])
    if dev.write(prefix + bytes(2)) != 7:
        raise IOError("Incomplete HID++ version request")
    deadline = time.monotonic() + 2
    while time.monotonic() < deadline:
        packet = bytes(dev.read(32, 100))
        if len(packet) == 7 and packet.startswith(prefix):
            return packet[5:]
    raise TimeoutError(f"No reply for stock version field {index}")


def enter_stock_bootloader(dev):
    # RQR12.10_B0032, bootloader minor version 02, build 0015.
    if (stock_version_field(dev, 1) != bytes.fromhex("12 10") or
            stock_version_field(dev, 2) != bytes.fromhex("00 32") or
            stock_version_field(dev, 4) != bytes.fromhex("02 15")):
        raise RuntimeError("Unsupported stock firmware or bootloader")
    try:
        written = dev.write(bytes.fromhex("10 ff 80 f0 49 43 50"))
    except OSError:
        return  # Reset can detach the HID interface during this transfer.
    if written != 7:
        raise IOError("Incomplete stock bootloader entry command")


@contextmanager
def connect_bootloader(*, stock_only=False):
    if sys.platform == "darwin":
        native = ctypes.CDLL(hid.__file__)
        native.hid_darwin_set_open_exclusive(0)
        if native.hid_darwin_get_open_exclusive():
            raise RuntimeError("Shared-access mode unavailable")
    with open_runtime() as runtime:
        boot_paths = paths(0xaaaa)
        stock_paths = paths(0xc52b)
        if len(stock_paths) + len(boot_paths) + int(runtime is not None) != 1:
            raise RuntimeError("Connect exactly one supported receiver")
        if runtime is not None:
            if stock_only:
                raise RuntimeError("Original stock firmware is required for backup")
            enter_xwave_bootloader(runtime)
        elif stock_paths:
            stock = open_one(0xc52b, 2)
            try:
                enter_stock_bootloader(stock)
            finally:
                stock.close()
    boot = open_one(0xaaaa, 12)
    try:
        yield Bootloader(boot, query)
    finally:
        boot.close()
