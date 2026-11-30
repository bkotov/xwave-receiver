"""Generate a single empty GFSK ACK for each eligible Xwave request."""
from pathlib import Path
import json
import time
import numpy as np
import pmt
from gnuradio import gr
from gnuradio.filter import firdes
from .protocol import ADDRESS, MAX_PAYLOAD_BYTES, crc16_bits

SPS = 4
SAMPLE_RATE = 8_000_000


def session_stem():
    output = Path(__file__).resolve().parents[1] / "captures" / "xwave"
    output.mkdir(parents=True, exist_ok=True)
    return str(output / f"run-{time.time_ns()}")


def make_reply(pid):
    address = np.unpackbits(np.frombuffer(ADDRESS, dtype=np.uint8))
    control = [0] * 6 + [pid >> 1, pid & 1, 1]  # Zero length, matching PID, NO_ACK.
    crc = crc16_bits([*address, *control])
    header = bytes([0xaa if ADDRESS[0] & 0x80 else 0x55]) + ADDRESS + ADDRESS[-1:] * 2
    bits = np.r_[np.unpackbits(np.frombuffer(header, np.uint8)), control,
                 np.unpackbits(np.frombuffer(crc.to_bytes(2, "big"), np.uint8))].astype(np.uint8)
    # Shape the NRZ symbols with the same BT and deviation as the live receiver.
    # Extend both ends while filtering, then emit exactly the frame and a quiet tail.
    nrz = np.repeat(bits.astype(float) * 2 - 1, SPS)
    taps = firdes.gaussian(1.0, SPS, 0.5, 4 * SPS)
    padded = np.pad(nrz, (len(taps)//2, (len(taps)-1)//2), mode="edge")
    freq = np.convolve(padded, taps, mode="valid")
    phase = np.cumsum(freq) * (2 * np.pi * 320000 / SAMPLE_RATE)
    iq = np.r_[.5 * np.exp(1j * phase), np.zeros(8 * SPS)].astype(np.complex64)
    packed = np.packbits(bits).tobytes()
    return (pmt.cons(pmt.PMT_NIL, pmt.init_c32vector(len(iq), iq)), packed, crc, len(bits), len(iq))


class XwaveAck(gr.basic_block):
    def __init__(self, stem):
        super().__init__("Xwave ACK generator", [], [])
        self.replies = [make_reply(pid) for pid in range(4)]
        self.offset = 0
        self.index_path = stem + "-index.jsonl"
        self.index = None
        self.iq = pmt.intern("iq")
        self.generated = pmt.intern("generated")
        request = pmt.intern("request")
        self.message_port_register_in(request)
        self.set_msg_handler(request, self.respond)
        self.message_port_register_out(self.iq)
        self.message_port_register_out(self.generated)

    def respond(self, msg):
        r = pmt.to_python(pmt.car(msg))
        if (not r["crc_ok"] or r["no_ack"] or not 0 < r["length"] <= MAX_PAYLOAD_BYTES
                or r["address"] != ADDRESS.hex(" ") or r["guard"] != (ADDRESS[-1:] * 2).hex(" ")):
            return
        waveform, packed, crc, nbits, nsamples = self.replies[r["pid"]]
        self.message_port_pub(self.iq, waveform)
        event = dict(channel_mhz=r["channel_mhz"], pid=r["pid"], rx_sample=r["sample"],
                     rx_seconds=r["rx_seconds"], rx_address=r["address"], rx_crc=r["crc_received"],
                     no_ack=1, crc=f"{crc:04X}", ack_hex=packed.hex(" ").upper(), frame_bits=nbits,
                     sample_rate=SAMPLE_RATE, record_samples=nsamples, file_ack_sample=self.offset)
        self.offset += nsamples
        self.message_port_pub(self.generated, pmt.cons(pmt.to_pmt(event), pmt.PMT_NIL))
        if self.index is None:
            self.index = open(self.index_path, "a", encoding="utf-8", buffering=1)
        self.index.write(json.dumps(event) + "\n")

    def stop(self):
        if self.index is not None:
            self.index.close()
            self.index = None
        return super().stop()
