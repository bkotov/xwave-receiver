"""Check that SDCC installed the radio ISR declared in the main translation unit."""
import re
import sys
from pathlib import Path

image = Path(sys.argv[1]).read_bytes()
symbols = Path(sys.argv[2]).read_text()
handler = re.search(r"^C:\s+([0-9A-Fa-f]+)\s+_radio_rx_irq\b", symbols, re.MULTILINE)
assert handler, "Radio IRQ handler missing from linked firmware"
address = int(handler[1], 16)
assert image[0x4b:0x4e] == b"\x02" + address.to_bytes(2, "big"), "RF vector must LJMP to radio_rx_irq"
assert image[address] == 0xd2 and image[address + 2] == 0x32, "Expected SETB bit followed by RETI"
print("Verified linked RF vector and two-instruction interrupt handler.")
