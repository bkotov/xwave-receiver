"""Exercise the receiver flow with synthetic radio hardware and captured ACK CRCs."""
import json
import os
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
import numpy as np
from PyQt5 import Qt
import xwave_receiver as flow
from hs6200.protocol import ADDRESS, parse_frame
from hs6200.xwave_events import XwaveEvents
from hs6200.xwave_panel import PacketTable, XwaveInbox
from synthetic_radio import DiscardRadioTx, SyntheticRadio, frame

NEUTRAL = bytes.fromhex("e1 c7 3b 0d 6d 2a f9 bc 51 8e 4c fd c1 65 d0 91")
ALIVE = bytes.fromhex("e1 b7 0a")


class XwaveTests(unittest.TestCase):
    def test_repeated_payload_display(self):
        app = Qt.QApplication.instance() or Qt.QApplication([])
        graph = Qt.QWidget()
        graph.packet_table = XwaveInbox()
        graph.run_stem = "unused"
        panel = PacketTable(graph)
        self.assertFalse(panel.hide_repeated.isChecked())
        panel.hide_repeated.setChecked(True)
        key = bytearray(NEUTRAL)
        key[7] ^= 4
        sample = 0
        def receive(air, pid, channel=2449):
            nonlocal sample
            sample += 2808
            packet = parse_frame(frame(air, pid=pid, address=ADDRESS))
            graph.packet_table.enqueue(dict(packet, channel_mhz=channel, sample=sample,
                                           rx_seconds=sample/4_000_000))

        receive(key, 0)
        receive(b"", 0)
        receive(ALIVE, 1)
        receive(key, 2)  # Same Data payload across a PID change and intervening ACK/Alive.
        receive(NEUTRAL, 3)
        receive(key, 0)
        receive(key, 1, channel=2445)
        panel.drain()
        panel.kind.setCurrentText("Data")
        self.assertEqual([r["details"] for r in reversed(panel.changes.rows) if r["frame_type"]=="Data"],
                         ["Pressed A", "Released A", "Pressed A", "Pressed A"])
        self.assertEqual(panel.proxy.rowCount(), 4)
        # Continue on the same channel beyond the raw history.
        packet = parse_frame(frame(key, pid=1, address=ADDRESS))
        for _ in range(panel.model.limit + 1):
            sample += 2808
            graph.packet_table.enqueue(dict(packet, channel_mhz=2445, sample=sample, rx_seconds=sample/4_000_000))
        while not graph.packet_table.queue.empty():
            panel.drain()
        self.assertEqual(panel.proxy.rowCount(), 4)
        panel.hide_repeated.setChecked(False)
        self.assertEqual(panel.proxy.rowCount(), panel.model.limit)

    def test_delta_and_key_state(self):
        decoder = XwaveEvents()
        sample = 0
        def event(air, pid, **options):
            nonlocal sample
            sample += 2808
            packet = parse_frame(frame(air, pid=pid, address=ADDRESS, **options))
            return decoder.describe(dict(packet, channel_mhz=2449, sample=sample))
        mouse = bytearray(NEUTRAL)
        mouse[2] ^= 1
        mouse[3] ^= 0xfe
        mouse[4] ^= 3
        key = bytearray(NEUTRAL)
        key[6] ^= 2
        key[7] ^= 4
        self.assertEqual(event(ALIVE, 0)["frame_type"], "Alive")
        p = event(mouse, 1)
        self.assertEqual((p["buttons"], p["dx"], p["dy"]), (1, -2, 3))
        self.assertIn("Pressed Left button", p["details"])
        self.assertEqual(event(mouse, 1)["event_type"], "Retry")
        self.assertEqual(event(mouse, 2)["details"], "ΔX -2, ΔY +3")
        self.assertEqual(event(key, 3, corrupt=True)["event_type"], "Invalid CRC")
        p = event(key, 3)
        self.assertIn("Released Left button", p["details"])
        self.assertIn("Pressed Left Shift", p["details"])
        self.assertIn("Pressed A", p["details"])
        media = bytearray(NEUTRAL)
        media[13] ^= 0x23
        media[14] ^= 2
        p = event(media, 0)
        self.assertEqual(p["consumer_usage"], 0x223)
        self.assertIn("Released A", p["details"])
        self.assertIn("Pressed Home", p["details"])
        self.assertEqual(event(NEUTRAL, 1)["details"], "Released Home")
        self.assertEqual(event(b"abc", 2)["event_type"], "Unknown data")
        for pid, wire, delta, label in ((0, 0x2b, 1, "Scroll up (+1)"), (1, 0xd5, -1, "Scroll down (-1)")):
            swipe = bytearray(NEUTRAL)
            swipe[5] = wire
            p = event(swipe, pid)
            self.assertEqual((p["event_type"], p["wheel"], p["details"]), ("Mouse", delta, label))
            self.assertEqual(event(swipe, pid)["event_type"], "Retry")
        self.assertEqual(event(NEUTRAL, 2)["wheel"], 0)

    def test_generated_flow(self):
        app = Qt.QApplication.instance() or Qt.QApplication([])
        requests = [frame(ALIVE, pid=i, address=ADDRESS) for i in range(4)]
        packets = requests + [requests[-1], frame(b"", no_ack=1, address=ADDRESS),
                              frame(NEUTRAL, no_ack=1, address=ADDRESS),
                              frame(NEUTRAL, corrupt=True, address=ADDRESS)]
        # Captured empty reply CRCs from the C-U0007, in PID order.
        crcs = ("219A", "01D8", "611E", "415C")
        for enabled in (False, True):
            with self.subTest(enabled=enabled), tempfile.TemporaryDirectory() as tmp:
                stem = str(Path(tmp)/"run")
                with (patch.object(flow, "session_stem", return_value=stem),
                      patch.object(flow.soapy, "source", return_value=SyntheticRadio(packets)),
                      patch.object(flow.soapy, "sink", side_effect=DiscardRadioTx)):
                    graph = flow.xwave_receiver()
                flow.snippets_main_after_init(graph)
                panel, ack = graph.packet_panel, graph.ack_panel
                self.assertFalse(ack.enable_ack.isChecked())
                ack.enable_ack.setChecked(enabled)
                panel.hide_bad.setChecked(True)
                panel.hide_repeated.setChecked(True)
                for box in panel.findChildren(Qt.QCheckBox):
                    if box.text().startswith("Log "):
                        box.setChecked(True)
                target = Path(stem+"-acks.cf32")
                generated = 5 if enabled else 0
                try:
                    graph.start()
                    until = time.monotonic()+5
                    while time.monotonic() < until:
                        app.processEvents()
                        panel.drain()
                        ack.model.drain(graph.ack_table)
                        if (panel.model.rowCount()==len(packets) and ack.model.rowCount()==generated
                                and target.stat().st_size == generated * (89 + 8) * 4 * 8):
                            break
                        time.sleep(.01)
                finally:
                    graph.stop()
                    graph.wait()
                    flow.snippets_main_after_stop(graph)
                    graph.close()
                self.assertEqual(panel.proxy.rowCount(), 3)  # One Alive, one ACK, one valid Data.
                panel.hide_bad.setChecked(False)
                self.assertEqual(panel.proxy.rowCount(), 4)
                panel.hide_repeated.setChecked(False)
                self.assertEqual(panel.proxy.rowCount(), len(packets))
                self.assertEqual(ack.model.rowCount(), generated)
                rx = [json.loads(l) for l in Path(stem+"-packets.jsonl").read_text().splitlines()]
                self.assertEqual([r["frame_type"] for r in rx], ["Alive"]*5+["ACK","Data","Data"])
                self.assertEqual([r["event_type"] for r in rx[-2:]], ["Idle","Invalid CRC"])
                self.assertEqual(len(Path(stem+"-data.jsonl").read_text().splitlines()), 2)
                iq = np.fromfile(target, dtype=np.complex64)
                self.assertEqual(len(iq), generated*(89+8)*4)
                if not enabled:
                    continue
                records = [json.loads(l) for l in Path(stem+"-index.jsonl").read_text().splitlines()]
                self.assertEqual([r["pid"] for r in records], [0,1,2,3,3])
                for r in records:
                    start = r["file_ack_sample"]
                    symbols = iq[start:start+89*4].reshape(-1,4)
                    bits = np.angle(symbols[:,1:] * symbols[:,:-1].conj()).sum(axis=1)>0
                    self.assertEqual(np.packbits(bits).tobytes().hex(" ").upper(), r["ack_hex"])
                    packet = parse_frame(bits[8:])
                    self.assertEqual((packet["pid"],packet["no_ack"],packet["length"],
                                      packet["crc_received"],packet["crc_ok"]),
                                     (r["pid"],1,0,crcs[r["pid"]],True))
