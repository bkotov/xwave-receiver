"""Validate an Xwave receiver image or install it on a C-U0007."""
import argparse
import binascii
from pathlib import Path

from application import DEFAULT_BACKUP, SIZE, program, stock_image
from package_image import PROFILE_OFFSET, RF_SETUP_BY_DBM

DEFAULT_IMAGE = Path(__file__).resolve().parent / "images/xwave-2449MHz-0dBm.bin"


def has_valid_profile_and_crc(data):
    return (len(data) == SIZE
            and data[PROFILE_OFFSET] <= 125
            and data[PROFILE_OFFSET + 1] in RF_SETUP_BY_DBM.values()
            and int.from_bytes(data[-2:], "big") == binascii.crc_hqx(data[:-2], 0xffff))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, default=DEFAULT_IMAGE)
    parser.add_argument("--write", action="store_true", help="Install on connected hardware")
    parser.add_argument("--backup-file", type=Path, default=DEFAULT_BACKUP,
                        help="Verified local stock backup required for --write")
    args = parser.parse_args()
    data = args.image.read_bytes()
    if not has_valid_profile_and_crc(data):
        parser.error("Invalid receiver image size, radio profile or image CRC")
    if not args.write:
        print("Receiver image verified.")
        return

    try:
        stock = stock_image(args.backup_file)
    except (OSError, ValueError) as error:
        parser.error(f"{error}. Supply a verified backup or run tools/backup.py on the stock receiver.")
    from receiver_usb import connect_bootloader, reboot
    with connect_bootloader() as target:
        installed = target.read()
        if installed != data:
            if installed != stock and not has_valid_profile_and_crc(installed):
                raise RuntimeError("Unrecognized installed application. Receiver left in bootloader.")
            program(target, data)
        reboot(target.device)
        print("Receiver image verified. Reboot requested.")


if __name__ == "__main__":
    main()
