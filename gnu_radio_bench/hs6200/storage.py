"""Message queues and output files for the receiver tables."""
import os
import time
from queue import Full, Queue

import pmt
from gnuradio import gr


def raw_path(stem, enabled, channel, gain):
    if not enabled:
        return os.devnull
    return f'{stem}-rx-{abs(channel)}MHz-{gain}dB-{time.time_ns()}.cf32'


class PacketInbox(gr.basic_block):
    def __init__(self, name='Packet Table'):
        super().__init__(name, [], [])
        self.queue = Queue(maxsize=4096)
        self.dropped = 0
        port = pmt.intern('packets')
        self.message_port_register_in(port)
        self.set_msg_handler(port, self.receive)

    def receive(self, message):
        self.enqueue(pmt.to_python(pmt.car(message)))

    def enqueue(self, packet):
        try:
            self.queue.put_nowait(packet)
        except Full:
            self.dropped += 1
            return False
        return True


class PacketLog:
    """One independently switchable JSONL writer, accessed under the inbox lock."""
    def __init__(self):
        self.file = None
        self.count = 0
        self.error = ''

    def set_path(self, path):
        self.close()
        if path:
            try:
                self.file = open(path, 'a', encoding='utf-8', buffering=1)
                self.error = ''
            except OSError as exc:
                self.error = str(exc)

    def close(self):
        if self.file is not None:
            try:
                self.file.close()
            except OSError as exc:
                self.error = str(exc)
            self.file = None

    def write(self, line):
        try:
            self.file.write(line)
            self.count += 1
        except OSError as exc:
            self.error = str(exc)
            self.close()
