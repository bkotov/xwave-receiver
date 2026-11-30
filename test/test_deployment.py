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
from application import SIZE, Simulated, stock_image


class DeploymentTests(unittest.TestCase):
    def setUp(self):
        self.stock = stock_image()
        self.target = Simulated(self.stock)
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
