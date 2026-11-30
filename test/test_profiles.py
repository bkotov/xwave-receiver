"""Check build-time profiles, CRC coverage and separation of code and settings."""
import binascii
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from flash import has_valid_profile_and_crc
from package_image import package

# Tiny reset-vector fixture. The register values below come from RF_SETUP bits 3:1.
reset_hex = ":040000000200037582\n:00000001FF"
for mhz in range(2400, 2526):
    for power, setup in ((-18, 8), (-12, 10), (-6, 12), (0, 14)):
        image = package(reset_hex, mhz, power)
        assert image[-4:-2] == bytes((mhz - 2400, setup))
        assert has_valid_profile_and_crc(image)

for channel, setup in ((126, 14), (49, 15)):
    image[-4:-2] = bytes((channel, setup))
    image[-2:] = binascii.crc_hqx(image[:-2], 0xffff).to_bytes(2, "big")
    assert not has_valid_profile_and_crc(image)

image = package(reset_hex)
image[-1] ^= 1
assert not has_valid_profile_and_crc(image)

# A linked byte at the start of the profile would be overwritten during packaging.
try:
    package(":0167FC00009C\n" + reset_hex)
except ValueError as error:
    assert "outside application" in str(error)
else:
    raise AssertionError("Overlapping code and radio profile accepted")
print("Verified all 504 radio profiles, CRC rejection and reserved image bounds.")
