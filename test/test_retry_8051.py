"""Run the device CRC and retry comparison in the 8051 simulator."""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

src = Path(__file__).resolve().parents[1] / "firmware"
sdcc = Path(shutil.which(sys.argv[1])).resolve()
sim = sdcc.with_name("s51")
with tempfile.TemporaryDirectory() as folder:
    work = Path(folder)
    (work / "check.c").write_text("""
#include "retry.h"
static __xdata uint8_t fifo[FIFO_BYTES];
volatile __xdata __at(0xf000) uint8_t result;

static uint8_t check_payload_crc(void) {
    for (uint16_t pattern = 0; pattern < 256; pattern++) {
        for (uint8_t i = 0; i < FIFO_BYTES; i++)
            fifo[i] = (uint8_t)(pattern + i * 37) ^ (uint8_t)(pattern >> (i % 3));
        for (uint8_t mode = 0; mode < 4; mode++) {
            uint8_t skip = (mode & 1) ? ALIGN_SKIP_NINE_BITS : ALIGN_FULL_GUARD;
            uint8_t length = (mode & 2) ? XWAVE_INPUT_BYTES : XWAVE_SHORT_BYTES;
            uint8_t offset = skip ? 2 : 3;
            uint16_t seed = 0x1234 ^ (pattern * 257u);
            uint16_t ref = seed;
            for (uint8_t i = 0; i < length; i++) {
                uint8_t value = hs6200_fifo_byte(fifo, offset + i, skip);
                ref = hs6200_crc_bits(ref, value, 0x80);
            }
            crc_dpl1 = 0x39;
            crc_dph1 = 0xa7;
            if (payload_crc(fifo + offset, length, skip, seed) != ref ||
                crc_dps != 0 || crc_dpl1 != 0x39 || crc_dph1 != 0xa7)
                return 0;
        }
    }
    return 1;
}

void main(void) {
    static const uint8_t widths[] = {7, 9, 20, 22};
    result = 0;
    for (uint8_t i = 0; i < FIFO_BYTES; i++) {
        fifo[i] = previous_frame[i] = 0xa5 ^ i;
    }
    if (exact_retry(fifo, 1)) goto done;
    for (uint8_t w = 0; w < sizeof(widths); w++) {
        cached_bytes = widths[w];
        tail_mask = (w & 1) ? 0x80 : 0xff;
        if (exact_retry(fifo, 0) || !exact_retry(fifo, 1)) goto done;
        for (uint8_t i = 0; i < FIFO_BYTES; i++) {
            for (uint8_t bit = 1; bit; bit <<= 1) {
                uint8_t covered = i + 1 < cached_bytes ||
                                  (i + 1 == cached_bytes && (bit & tail_mask));
                fifo[i] ^= bit;
                if (exact_retry(fifo, 1) == covered) goto done;
                fifo[i] ^= bit;
            }
        }
    }
    if (check_payload_crc()) result = 0xa5;
done:
    for (;;) {}
}
""")
    subprocess.run([str(sdcc), "-mmcs51", "--std-sdcc11", "-I", str(src), "check.c"],
                   cwd=work, check=True, capture_output=True)
    run = subprocess.run([str(sim), "-t", "C52", "-q", "-b", "check.ihx"],
                         input=("set memory cpu_0_cfg 2 1 0x84 0x85\n"
                                "set memory cpu_0_cfg 1 0x92\n"
                                "step 12000000\ndump xram 0xf000 0xf000\nquit\n"),
                         cwd=work, capture_output=True, text=True, check=True, timeout=20)
    if not re.search(r"^0xf000\s+a5\b", run.stdout, re.M | re.I):
        raise AssertionError(run.stdout)
print("8051 simulator passed 704 single-bit changes, empty-cache and reset checks, and 1024 payload CRC comparisons.")
