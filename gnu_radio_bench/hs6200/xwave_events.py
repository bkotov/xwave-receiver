"""Decode the fields used by the Xwave USB receiver, in capture order."""
from .protocol import ADDRESS, CHANNEL_RATE

PREFIX_MASK = bytes.fromhex("80 f5 3b 0d 6d 2a f9 bc 51 8e")
MODIFIERS = ("Left Ctrl", "Left Shift", "Left Alt", "Left GUI",
             "Right Ctrl", "Right Shift", "Right Alt", "Right GUI")
KEYS = dict(enumerate("ABCDEFGHIJKLMNOPQRSTUVWXYZ", 4))
KEYS.update(enumerate("1234567890", 0x1e))
KEYS.update(enumerate(("Enter", "Esc", "Backspace", "Tab", "Space", "-", "=", "[", "]",
                       "\\", "Non-US #", ";", "'", "Grave", ",", ".", "/", "Caps Lock"), 0x28))
KEYS.update({0x3a+i: f"F{i+1}" for i in range(12)})
KEYS.update(enumerate(("Print Screen", "Scroll Lock", "Pause", "Insert", "Home", "Page Up",
                       "Delete", "End", "Page Down", "Right", "Left", "Down", "Up"), 0x46))
CONSUMER = {0xb5: "Next track", 0xb6: "Previous track", 0xcd: "Play/Pause", 0xe2: "Mute",
            0xe9: "Volume up", 0xea: "Volume down", 0x183: "Media configuration",
            0x18a: "Mail", 0x196: "Internet browser", 0x221: "Search", 0x223: "Home"}


class XwaveEvents:
    def __init__(self):
        self.channel = None
        self.previous = None
        self.held = {}

    def describe(self, packet):
        channel = packet["channel_mhz"]
        if channel != self.channel:
            self.channel = channel
            self.previous = None
            self.held = {}
        air = bytes.fromhex(packet["on_air_payload"])
        prefix = bytes.fromhex(packet["decoded_prefix"])
        kind = "ACK" if not air else "Alive" if len(air) == 3 and prefix[:2] == b"\x61\x42" else "Data"
        fields = dict(frame_type=kind, event_type=kind, details="")
        if not packet["crc_ok"]:
            return dict(fields, event_type="Invalid CRC")
        if (packet["address"] != ADDRESS.hex(" ") or packet["guard"] != (ADDRESS[-1:] * 2).hex(" ")):
            return dict(fields, event_type="Unknown")
        if not air:
            return fields
        identity = (packet["pid"], packet["frame_bits"])
        sample = packet["sample"]
        retry = (self.previous is not None and self.previous[0] == identity
                 and 0 <= sample - self.previous[1] <= CHANNEL_RATE // 500)
        self.previous = identity, sample
        if kind == "Alive":
            return dict(fields, details=prefix.hex(" "))
        if len(air) != 16 or prefix[:2] != b"\x61\x32":
            return dict(fields, event_type="Unknown data")
        report = bytes(a ^ b for a, b in zip(air, PREFIX_MASK))
        dx, dy, wheel = (int.from_bytes(report[i:i+1], "little", signed=True) for i in (3, 4, 5))
        usage = (air[13] ^ 0x65) | ((air[14] ^ 0xd0) << 8)
        held = {}
        for bit, name in enumerate(MODIFIERS):
            if report[6] & (1 << bit):
                held["Keyboard", 0xe0 + bit] = name
        for key in report[7:10]:
            if key:
                held["Keyboard", key] = KEYS.get(key, f"key 0x{key:02X}")
        for bit, name in enumerate(("Left button", "Right button")):
            if report[2] & (1 << bit):
                held["Mouse", bit] = name
        if usage:
            held["Consumer", usage] = CONSUMER.get(usage, f"usage 0x{usage:04X}")
        fields.update(dx=dx, dy=dy, wheel=wheel, buttons=report[2] & 3, modifiers=report[6],
                      keys=[k for k in report[7:10] if k], consumer_usage=usage)
        scroll = f"Scroll {'up' if wheel > 0 else 'down'} ({wheel:+d})" if wheel else ""
        if retry:
            state = list(held.values())
            if dx or dy:
                state.append(f"ΔX {dx:+d}, ΔY {dy:+d}")
            if scroll:
                state.append(scroll)
            return dict(fields, event_type="Retry", details=", ".join(state) or "Neutral input")
        changes = []
        for group in self.held:
            if group not in held:
                changes.append((group[0], f"Released {self.held[group]}"))
        for group, name in held.items():
            if group not in self.held:
                changes.append((group[0], f"Pressed {name}"))
        self.held = held
        if dx or dy:
            changes.append(("Mouse", f"ΔX {dx:+d}, ΔY {dy:+d}"))
        if scroll:
            changes.append(("Mouse", scroll))
        if changes:
            return dict(fields, event_type=" + ".join(dict.fromkeys(k for k, _ in changes)),
                        details=", ".join(detail for _, detail in changes))
        return dict(fields, event_type="Held" if held else "Idle", details=", ".join(held.values()))
