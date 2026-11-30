"""Back up the original Logitech application before installing the Xwave receiver."""
import argparse
import os
from pathlib import Path
import tempfile

from application import DEFAULT_BACKUP, validate_stock


def save_backup(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent) as tmp:
        tmp.write(data)
        tmp.flush()
        os.fsync(tmp.fileno())
        # Publish only the complete file, without replacing another backup.
        os.link(tmp.name, path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backup-file", type=Path, default=DEFAULT_BACKUP,
                        help="Destination for the verified application backup")
    path = parser.parse_args().backup_file
    if path.exists():
        parser.error(f"File already exists: {path}. Use tools/recover.py to verify it.")

    from receiver_usb import connect_bootloader, reboot
    with connect_bootloader(stock_only=True) as target:
        data = target.read()
        validate_stock(data)
        # Only request a reboot once the installed application is known to be stock.
        try:
            if target.read() != data:
                raise IOError("Stock application reads differ")
            save_backup(path, data)
        finally:
            reboot(target.device)
    print(f"Verified stock backup saved to {path}")


if __name__ == "__main__":
    main()
