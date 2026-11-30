"""Local USB management of the Xwave receiver via its Consumer HID feature."""
from contextlib import contextmanager
import ctypes
import hid

MODES = ("active", "withholding ACKs", "listening for wake")
RELEASE = 0x5828


@contextmanager
def open_runtime():
    # Share the HID interface with the OS on macOS.
    ctypes.CDLL(hid.__file__).hid_darwin_set_open_exclusive(0)
    entries = [d for d in hid.enumerate(0x1915, 0x0102)
               if (d["usage_page"], d["usage"]) == (0x0c, 1)]
    if len(entries) > 1:
        raise RuntimeError("More than one receiver is connected")
    if not entries or entries[0]["release_number"] != RELEASE:
        yield None
        return
    dev = hid.device()
    dev.open_path(entries[0]["path"])
    try:
        yield dev
    finally:
        dev.close()


def status(dev):
    report = bytes(dev.get_feature_report(0, 9))
    if report.startswith(b"\x00"):
        report = report[1:]
    if len(report) != 8 or report[:3] != b"XW\x01" or report[3] >= len(MODES):
        raise RuntimeError("Unrecognized receiver management report")
    return dict(mode=MODES[report[3]], standby_entries=report[4], wakes=report[5],
                withheld_acks=int.from_bytes(report[6:8], "little"))


def request_bootloader(dev):
    status(dev)
    written = dev.send_feature_report(b"\x00XWBOOT\x01\x00")
    if written != 9:
        raise IOError("Incomplete bootloader command")
