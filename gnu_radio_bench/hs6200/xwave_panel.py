"""Live packet and generated-ACK views for the Xwave flow."""
import json
from collections import Counter
from queue import Empty
from threading import Lock

from PyQt5 import Qt
from .storage import PacketInbox, PacketLog
from .xwave_events import XwaveEvents


class XwaveInbox(PacketInbox):
    def __init__(self):
        super().__init__("Xwave packet table")
        self.events = XwaveEvents()
        self.counts = Counter()
        self.lock = Lock()
        self.packets, self.data = PacketLog(), PacketLog()

    def enqueue(self, packet):
        with self.lock:
            packet.update(self.events.describe(packet))
            state = "OK" if packet["crc_ok"] else "BAD"
            packet["crc_display"] = f"{state} {packet['crc_received']} / {packet['crc_calculated']}"
            self.counts[packet["frame_type"] if packet["crc_ok"] else "Bad CRC"] += 1
            log_data = self.data.file and packet["frame_type"] == "Data"
            if self.packets.file or log_data:
                line = json.dumps(packet, separators=(",", ":")) + "\n"
                if self.packets.file:
                    self.packets.write(line)
                if log_data:
                    self.data.write(line)
            super().enqueue(packet)

    def set_log(self, writer, path):
        with self.lock:
            writer.set_path(path)

    def stop(self):
        with self.lock:
            self.packets.close()
            self.data.close()
        return super().stop()


class PacketRows(Qt.QAbstractTableModel):
    def __init__(self, columns, limit, parent):
        super().__init__(parent)
        self.columns = columns
        self.limit = limit
        self.rows = []

    def rowCount(self, parent=Qt.QModelIndex()):
        return 0 if parent.isValid() else len(self.rows)

    def columnCount(self, parent=Qt.QModelIndex()):
        return 0 if parent.isValid() else len(self.columns)

    def headerData(self, section, orientation, role):
        if role == Qt.Qt.DisplayRole and orientation == Qt.Qt.Horizontal:
            return self.columns[section][0]
        return None

    def data(self, index, role):
        if index.isValid() and role in (Qt.Qt.DisplayRole, Qt.Qt.ToolTipRole):
            key = self.columns[index.column()][1]
            value = self.rows[index.row()][key]
            return f"{value:.6f}" if key == "rx_seconds" else str(value)
        return None

    def drain(self, inbox):
        batch = []
        for _ in range(min(400, self.limit)):
            try:
                batch.append(inbox.queue.get_nowait())
            except Empty:
                break
        self.prepend(batch)
        return batch

    def prepend(self, batch):
        if not batch:
            return
        keep = self.limit - len(batch)
        if len(self.rows) > keep:
            self.beginRemoveRows(Qt.QModelIndex(), keep, len(self.rows) - 1)
            del self.rows[keep:]
            self.endRemoveRows()
        self.beginInsertRows(Qt.QModelIndex(), 0, len(batch) - 1)
        self.rows[:0] = reversed(batch)
        self.endInsertRows()


class PacketFilter(Qt.QSortFilterProxyModel):
    def __init__(self, parent):
        super().__init__(parent)
        self.kind = "All"
        self.hide_bad = False

    def filterAcceptsRow(self, row, parent):
        packet = self.sourceModel().rows[row]
        return ((self.kind == "All" or self.kind == packet["frame_type"])
                and (not self.hide_bad or packet["crc_ok"]))


def table_view(parent, model, widths):
    view = Qt.QTableView(parent)
    view.setModel(model)
    view.setSelectionBehavior(Qt.QAbstractItemView.SelectRows)
    view.verticalHeader().hide()
    for i, width in enumerate(widths):
        view.setColumnWidth(i, width)
    view.horizontalHeader().setStretchLastSection(True)
    return view


class PacketTable(Qt.QWidget):
    def __init__(self, graph):
        super().__init__(graph)
        self.inbox = graph.packet_table
        columns = (("RX time (s)", "rx_seconds"), ("MHz", "channel_mhz"), ("Type", "frame_type"),
                   ("PID", "pid"), ("NO_ACK", "no_ack"), ("Event type", "event_type"),
                   ("Event details", "details"), ("CRC RX / calculated", "crc_display"),
                   ("Decoded prefix", "decoded_prefix"), ("Payload on air", "on_air_payload"))
        self.model = PacketRows(columns, 2000, self)
        # Keep the first row of a long run even when its copies fill the raw history.
        self.changes = PacketRows(columns, 2000, self)
        self.last_payload = {}
        self.proxy = PacketFilter(self)
        self.proxy.setSourceModel(self.model)
        self.table = table_view(self, self.proxy, (83, 50, 55, 34, 60, 105, 230, 138, 110))
        layout = Qt.QVBoxLayout(self)
        controls = Qt.QHBoxLayout()
        controls.addWidget(Qt.QLabel("Message type"))
        self.kind = Qt.QComboBox()
        self.kind.addItems(("All", "Alive", "Data", "ACK"))
        controls.addWidget(self.kind)
        self.hide_bad = Qt.QCheckBox("Hide bad CRC")
        controls.addWidget(self.hide_bad)
        self.hide_repeated = Qt.QCheckBox("Hide repeated events")
        self.hide_repeated.setToolTip("Show the first packet when the on-air payload changes for each message type.")
        controls.addWidget(self.hide_repeated)
        self.kind.currentTextChanged.connect(self.filter_rows)
        self.hide_bad.toggled.connect(self.filter_rows)
        self.hide_repeated.toggled.connect(self.filter_rows)
        for title, writer, suffix in (("Log received packets", self.inbox.packets, "packets"),
                                      ("Log Data packets", self.inbox.data, "data")):
            check = Qt.QCheckBox(title)
            path = f"{graph.run_stem}-{suffix}.jsonl"
            check.setToolTip(path)
            check.toggled.connect(lambda on, w=writer, p=path: self.inbox.set_log(w, p if on else None))
            controls.addWidget(check)
        controls.addStretch()
        layout.addLayout(controls)
        self.status = Qt.QLabel()
        layout.addWidget(self.status)
        layout.addWidget(self.table)
        self.timer = Qt.QTimer(self)
        self.timer.timeout.connect(self.drain)
        self.timer.start(100)
        self.drain()

    def filter_rows(self):
        self.proxy.kind = self.kind.currentText()
        self.proxy.hide_bad = self.hide_bad.isChecked()
        self.proxy.setSourceModel(self.changes if self.hide_repeated.isChecked() else self.model)
        self.proxy.invalidateFilter()

    def drain(self):
        changes = []
        for packet in self.model.drain(self.inbox):
            stream = (packet["channel_mhz"], packet["address"], packet["frame_type"], packet["crc_ok"])
            payload = packet["on_air_payload"]
            if self.last_payload.get(stream) != payload:
                self.last_payload[stream] = payload
                changes.append(packet)
        self.changes.prepend(changes)
        with self.inbox.lock:
            stats = [f"{k} {self.inbox.counts[k]:,}" for k in ("Alive", "Data", "ACK", "Bad CRC")]
            for name, writer in (("RX log", self.inbox.packets), ("Data log", self.inbox.data)):
                if writer.error or writer.file or writer.count:
                    stats.append(f"{name} {writer.error or writer.count}")
            stats.append(f"Display drops {self.inbox.dropped}")
        self.status.setText("   ·   ".join(stats))


class AckTable(Qt.QGroupBox):
    def __init__(self, graph):
        super().__init__("Generated ACKs", graph)
        layout = Qt.QVBoxLayout(self)
        self.enable_ack = Qt.QCheckBox("Enable ACK")
        self.enable_ack.setChecked(graph.frames.ack_enabled)
        self.enable_ack.toggled.connect(graph.frames.set_ack_enabled)
        layout.addWidget(self.enable_ack)
        self.model = PacketRows((("Request RX time (s)", "rx_seconds"), ("MHz", "channel_mhz"),
                                 ("PID", "pid"), ("NO_ACK", "no_ack"), ("Request CRC", "rx_crc"),
                                 ("ACK CRC", "crc"), ("Generated frame", "ack_hex")), 500, self)
        self.table = table_view(self, self.model, (145, 65, 45, 75, 100, 85))
        self.table.setMaximumHeight(155)
        layout.addWidget(self.table)
        self.timer = Qt.QTimer(self)
        self.timer.timeout.connect(lambda: self.model.drain(graph.ack_table))
        self.timer.start(100)
