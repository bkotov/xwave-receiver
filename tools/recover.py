"""Verify or restore the Logitech RQR12.10_B0032 application."""
import argparse

from application import SIZE, Simulated, program, stock_image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="Restore stock firmware on hardware")
    args = parser.parse_args()
    stock = stock_image()
    program(Simulated(bytes([0xff]) * SIZE), stock)
    if not args.write:
        print("Offline stock restoration verified.")
        return

    from receiver_usb import connect_bootloader, reboot
    with connect_bootloader() as target:
        if target.read() != stock:
            program(target, stock)
        reboot(target.device)
        print("Stock application verified. Reboot requested.")


if __name__ == "__main__":
    main()
