"""Finite IQ source and in-memory sink for the LimeSDR flow."""
import numpy as np
from gnuradio import blocks, gr

from hs6200.protocol import ADDRESS, crc16_bits


def frame(air, no_ack=0, pid=3, corrupt=False, address=ADDRESS):
    header = np.unpackbits(np.frombuffer(address + address[-1:] * 2, np.uint8)).tolist()
    control = [int(b) for b in f'{len(air):06b}{pid:02b}{no_ack}']
    payload = np.unpackbits(np.frombuffer(air, np.uint8)).tolist()
    crc = crc16_bits(header[:40] + control + payload) ^ int(corrupt)
    return header + control + payload + [int(b) for b in f'{crc:016b}']


class SyntheticRadio(gr.hier_block2):
    def __init__(self, frames):
        super().__init__('Synthetic IQ', gr.io_signature(0, 0, 0), gr.io_signature(1, 1, 8))
        iq = np.zeros(650000, dtype=np.complex64)
        for i, bits in enumerate(frames):
            symbols = np.repeat(2*np.array([1, 0]*4 + bits + [0]*8, dtype=float)-1, 4)
            taps = np.exp(-.5*np.arange(-8, 9)**2)
            smooth = np.convolve(symbols, taps/taps.sum(), 'same')
            burst = np.exp(2j*np.pi*np.cumsum(smooth) * (-1)**i * 350000/8000000)
            start = 500000 + i*5620
            iq[start:start+len(burst)] = burst
        iq *= np.exp(.5j*np.pi*np.arange(len(iq))).astype(np.complex64)
        self.source = blocks.vector_source_c(iq, False)
        self.connect(self.source, self)

    def noop(self, *args):
        pass

    set_frequency = set_sample_rate = set_bandwidth = set_antenna = set_frequency_correction = noop
    set_gain_mode = set_gain = set_dc_offset_mode = set_dc_offset = set_iq_balance = write_setting = noop


class DiscardRadioTx(gr.hier_block2):
    """Terminate the graph's optional radio branch in memory during tests."""
    def __init__(self, *args):
        super().__init__('Discard synthetic TX', gr.io_signature(1, 1, gr.sizeof_gr_complex),
                         gr.io_signature(0, 0, 0))
        self.sink = blocks.null_sink(gr.sizeof_gr_complex)
        self.connect(self, self.sink)

    set_sample_rate = set_bandwidth = set_frequency = set_frequency_correction = set_gain = SyntheticRadio.noop
