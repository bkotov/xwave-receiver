import numpy as np
import pmt
from gnuradio import gr

from .protocol import CHANNEL_RATE, HEADER_BITS, MAX_FRAME_BITS, MAX_PAYLOAD_BYTES, SYMBOL_RATE, SYNC_BITS, frame_length, parse_frame


class PacketDecoder(gr.sync_block):
    """Combine two timing phases and both polarities into one PDU per frame."""

    def __init__(self, channel=2449):
        super().__init__('HS6200 Packet Decoder', [np.uint8, np.uint8], [])
        self.channel = channel
        self.ack_enabled = False
        self.active_channel = None
        self.packets = pmt.intern('packets')
        self.ack_request = pmt.intern('ack_request')
        for port in (self.packets, self.ack_request):
            self.message_port_register_out(port)
        self.tags = [(pmt.intern('sync'), 1), (pmt.intern('sync_inv'), -1)]

    def set_ack_enabled(self, enabled):
        self.ack_enabled = bool(enabled)

    def work(self, input_items, output_items):
        count = min(map(len, input_items))
        begin = self.nitems_read(0)
        end = begin + count
        channel = self.channel
        if self.active_channel != channel:
            self.valid_from = begin + (0 if self.active_channel is None else SYMBOL_RATE // 20)
            self.active_channel = channel
            self.tail = [np.empty(0, np.uint8), np.empty(0, np.uint8)]
            self.pending = []
        base = begin - len(self.tail[0])
        data = []
        for lane, old in enumerate(self.tail):
            data.append(np.concatenate((old, input_items[lane][:count])))
            for key, sign in self.tags:
                for tag in self.get_tags_in_range(lane, begin, end, key):
                    pos = int(tag.offset) - SYNC_BITS
                    if pos >= self.valid_from:
                        self.pending.append((pos, lane, sign, pmt.to_long(tag.value)))
        self.pending.sort()
        # Wait until both phase tags and their length fields have arrived.
        while self.pending and self.pending[0][0] + HEADER_BITS + 2 <= end:
            first = self.pending[0][0]
            near = []
            for hit in self.pending:
                if hit[0] > first + 2:
                    break
                near.append(hit)
            candidates = []
            incomplete = False
            for pos, lane, sign, errors in near:
                bits = data[lane][pos-base:pos-base+MAX_FRAME_BITS]
                if sign < 0:
                    bits = 1 - bits
                size = frame_length(bits)
                if len(bits) < size:
                    incomplete = True
                    continue
                packet = parse_frame(bits[:size])
                sample = max(0, 2 * pos + lane - 2)
                candidates.append((packet, errors, sample, sign))
            if incomplete and not any(p['crc_ok'] for p, *_ in candidates):
                break
            del self.pending[:len(near)]
            packet, errors, sample, sign = max(candidates, key=lambda c: (c[0]['crc_ok'], -c[1]))
            packet.update(sample=sample, rx_seconds=sample/CHANNEL_RATE, channel_mhz=abs(channel),
                          polarity=sign, sync_errors=errors)
            air = bytes.fromhex(packet['on_air_payload'])
            message = pmt.cons(pmt.to_pmt(packet), pmt.init_u8vector(len(air), list(air)))
            self.message_port_pub(self.packets, message)
            if (self.ack_enabled and packet['crc_ok'] and not packet['no_ack']
                    and 0 < packet['length'] <= MAX_PAYLOAD_BYTES):
                self.message_port_pub(self.ack_request, message)
        self.tail = [d[-(MAX_FRAME_BITS + 4):].copy() for d in data]
        return count
