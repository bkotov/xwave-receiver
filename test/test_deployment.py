"""Exercise the flash and recovery entry points with application flash in memory."""
from contextlib import contextmanager
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import flash
import recover
from application import PAGE, SIZE, stock_image


class SimulatedFlash:
    def __init__(self, initial):
        self.memory = bytearray(initial)
    def erase(self, addr):
        assert addr % PAGE == 0 and 0 <= addr <= SIZE-PAGE
        self.memory[addr:addr+PAGE] = bytes([255])*PAGE
    def write(self, addr, chunk):
        assert chunk and 0 <= addr < SIZE and addr+len(chunk) <= SIZE
        assert addr//16 == (addr+len(chunk)-1)//16 and len(chunk)<=16
        assert all(x == 255 for x in self.memory[addr:addr+len(chunk)])
        self.memory[addr:addr+len(chunk)] = chunk
    def read(self):
        return bytes(self.memory)


class DeploymentTests(unittest.TestCase):
    def setUp(self):
        self.stock = stock_image()
        self.target = SimulatedFlash(self.stock)
        self.target.device = object()

        @contextmanager
        def connect():
            yield self.target

        self.usb = SimpleNamespace(connect_bootloader=connect, reboot=Mock())
        transport = patch.dict(sys.modules, {"receiver_usb": self.usb})
        transport.start()
        self.addCleanup(transport.stop)

    def run_tool(self, module, *args):
        with patch.object(sys, "argv", [module.__name__, "--write", *args]):
            module.main()

    def test_release_and_recovery(self):
        self.run_tool(flash)
        self.assertEqual(self.target.read(), flash.DEFAULT_IMAGE.read_bytes())
        self.run_tool(recover)
        self.assertEqual(self.target.read(), self.stock)

    def test_unknown_installed_image(self):
        self.target.memory[:] = bytes(SIZE)
        with self.assertRaisesRegex(RuntimeError, "Unrecognized"):
            self.run_tool(flash)
        self.assertEqual(self.target.read(), bytes(SIZE))
        self.usb.reboot.assert_not_called()

    def test_failed_readback_stays_in_bootloader(self):
        self.target.write = Mock()
        with self.assertRaisesRegex(IOError, "Readback mismatch"):
            self.run_tool(flash)
        self.assertEqual(self.target.memory[0], 0xff)
        self.usb.reboot.assert_not_called()


if __name__ == "__main__":
    unittest.main()
