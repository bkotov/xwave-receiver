"""Exercise the bridge on captured radio frames, including retries."""
import ctypes
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
def reference_crc(bits):
    crc = 0xffff
    for bit in bits:
        feedback = (crc >> 15) ^ int(bit)
        crc = ((crc << 1) & 0xffff) ^ (0x1021 if feedback else 0)
    return crc


with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "bridge.c"
    source.write_text("""
#include <stdint.h>
#include <string.h>
#include "input.h"
#include "retry.h"
static struct rx_history history;
int ack_pid(void) { return history.wants_ack ? history.pid : -1; }
uint8_t ack_byte(uint8_t pid, uint8_t i) { return empty_ack[pid][i]; }
void encode_ack(uint8_t *out, const uint8_t *addr, uint8_t pid) {
    hs6200_encode_empty_ack(out, addr[HS6200_ADDRESS_BYTES - 1], hs6200_address_crc(addr), pid);
}
uint16_t read_control(const uint8_t *fifo, uint8_t guard, uint8_t *alignment) {
    return hs6200_read_control(fifo, guard, alignment);
}
void reset(void) { init_xwave_link(); history.seen = 0; cached_bytes = 0; }
int check(uint8_t *fifo, uint8_t skip, struct xwave_hid_reports *out) {
    /* The hardware normalizes polarity, then tries both alignments. */
    if (exact_retry(fifo,history.seen)) {
        history.wants_ack=1;
        return 1;
    }
    uint8_t status = validate_fifo(fifo, &history, &skip);
    if (history.wants_ack) {
        if (status != REPEAT_SHORT && status != REPEAT_LONG) cache_request(fifo,status,skip);
    } else if (status>=NEW_SHORT) cached_bytes=0;
    if (status==NEW_INPUT) status=map_long_input(fifo,skip,out);
    return status < NEW_SHORT ? 0 : status == NEW_INPUT ? 2 : 1;
}
""")
    library = Path(tmp) / "bridge.dylib"
    subprocess.run(["cc","-shared","-fPIC","-Wall","-Werror","-I",str(here.parent/"firmware"),str(source),"-o",str(library)],check=True)
    code = ctypes.CDLL(str(library))
    code.check.argtypes = [ctypes.c_char_p,ctypes.c_uint8,ctypes.c_void_p]
    out = ctypes.create_string_buffer(13)
    # Validate all four empty ACK frames against independently logged Lime
    # reference vectors, including the guard, nine control bits and packed CRC.
    code.reset()
    for pid, crc in enumerate((0x219a, 0x01d8, 0x611e, 0x415c)):
        wire = f"{0x5959:016b}{pid:08b}1{crc:016b}0000000"
        actual = bytes(code.ack_byte(pid, i) for i in range(6))
        assert actual == int(wire, 2).to_bytes(6, "big")
    # Change the address and guard independently of the captured reference.
    # Python builds the entire protected bit stream, without C packing helpers.
    code.encode_ack.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint8]
    code.encode_ack.restype = None
    code.read_control.argtypes = [ctypes.c_char_p, ctypes.c_uint8, ctypes.POINTER(ctypes.c_uint8)]
    code.read_control.restype = ctypes.c_uint16
    for addr in (bytes.fromhex("ad 8e 11 69 d9"), bytes.fromhex("2d 8e 11 69 59")):
        address_bits = "".join(f"{b:08b}" for b in addr)
        for pid in range(4):
            control_bits = f"000000{pid:02b}1"
            crc = reference_crc(address_bits + control_bits)
            wire_bits = f"{addr[-1]:08b}" * 2 + control_bits + f"{crc:016b}" + "0" * 7
            encoded = ctypes.create_string_buffer(6)
            code.encode_ack(encoded, addr, pid)
            assert encoded.raw == int(wire_bits, 2).to_bytes(6, "big")
            for skip in (0, 9):
                fifo = int(wire_bits[skip:].ljust(48, "0"), 2).to_bytes(6, "big")
                alignment = ctypes.c_uint8(0xff)
                assert code.read_control(fifo, addr[-1], ctypes.byref(alignment)) == (pid << 1 | 1)
                assert alignment.value == skip
    print("Verified NO_ACK=1 and CRC for all four PIDs against the Lime reference and two additional addresses.")
    # Check NO_ACK on a valid short frame for both FIFO alignments. Its CRC
    # changes with the control bit. An independent bit loop builds the fixture.
    for skip in (0,9):
        for pid in range(4):
            for no_ack in (0,1):
                address_bits=f"{int('ad8e116959',16):040b}"
                body=f"{(3<<3)|(pid<<1)|no_ack:09b}"+f"{int('e1b70a',16):024b}"
                crc=reference_crc(address_bits + body)
                tail=f"{0x5959:016b}"+body+f"{crc:016b}"
                fifo=int(tail[skip:].ljust(176,"0"),2).to_bytes(22,"big")
                code.reset()
                for copy in range(2):
                    assert code.check(fifo,skip,out)==1
                    assert code.ack_pid()==(-1 if no_ack else pid)
                if not no_ack:
                    # Each address-filtered wire bit up to and including CRC
                    # must change the retry comparison. Padding may vary.
                    for bit in range(len(tail)-skip):
                        mutated=bytearray(fifo)
                        mutated[bit//8]^=1<<(7-bit%8)
                        assert code.check(bytes(mutated),skip,out)==0 and code.ack_pid()==-1
                    padded=bytearray(fifo); padded[-1]^=255
                    assert code.check(bytes(padded),skip,out)==1 and code.ack_pid()==pid
                bad=bytearray(fifo); bad[5]^=0x10
                assert code.check(bytes(bad),skip,out)==0 and code.ack_pid()==-1
    # Exact packet fields from the labeled media-button run, including a release.
    # Tuples hold the two on-air field bytes, PID, captured CRC, and HID usage.
    media = [("8cd0", 2, "aeef", 0xe9), ("8fd0", 0, "b437", 0xea),
             ("d3d0", 0, "9f98", 0xb6), ("d0d0", 2, "8540", 0xb5),
             ("a8d0", 2, "f4e9", 0xcd), ("87d0", 2, "5e1e", 0xe2),
             ("e6d1", 2, "c174", 0x183)]
    release = ("65d0", 3, "b18b", 0)
    for skip in (0, 9):
        code.reset()
        for press in media:
            for field, pid, crc, usage in (press, release):
                payload = "e1c73b0d6d2af9bc518e4cfdc1" + field + "91"
                bits = f"{0x5959:016b}{16:06b}{pid:02b}0{int(payload,16):0128b}{int(crc,16):016b}"
                fifo = int(bits[skip:].ljust(176, "0"), 2).to_bytes(22, "big")
                assert code.check(fifo, skip, out) == 2
                assert out.raw == bytes(11) + usage.to_bytes(2, "little")
                assert code.check(fifo, skip, out) == 1
    print("Verified all seven captured Consumer usages, releases and retries on both FIFO alignments.")
