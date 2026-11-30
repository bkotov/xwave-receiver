"""Exercise the flash and recovery entry points with application flash in memory."""
import binascii
from contextlib import contextmanager, redirect_stderr
import hashlib
import io
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import application
import backup
import flash
import recover
from application import PAGE, SIZE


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
        body = bytes(i % 251 for i in range(SIZE - 2))
        self.stock = body + binascii.crc_hqx(body, 0xffff).to_bytes(2, "big")
        pin = patch.object(application, "STOCK", hashlib.sha256(self.stock).hexdigest())
        pin.start()
        self.addCleanup(pin.stop)
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "stock.bin"
        self.target = SimulatedFlash(self.stock)
        self.target.device = object()

        @contextmanager
        def connect(*, stock_only=False):
            yield self.target

        self.usb = SimpleNamespace(connect_bootloader=connect, reboot=Mock())
        transport = patch.dict(sys.modules, {"receiver_usb": self.usb})
        transport.start()
        self.addCleanup(transport.stop)

    def run_tool(self, module, *args):
        with patch.object(sys, "argv", [module.__name__, "--backup-file", str(self.path), *args]):
            module.main()

    def test_release_and_recovery(self):
        self.run_tool(backup)
        self.assertEqual(self.path.read_bytes(), self.stock)
        self.run_tool(recover)
        self.run_tool(flash, "--write")
        self.assertEqual(self.target.read(), flash.DEFAULT_IMAGE.read_bytes())
        self.run_tool(recover, "--write")
        self.assertEqual(self.target.read(), self.stock)

    def test_install_and_replace_custom_build(self):
        self.path.write_bytes(self.stock)
        custom = bytearray(flash.DEFAULT_IMAGE.read_bytes())
        custom[16] ^= 1
        custom[-2:] = binascii.crc_hqx(custom[:-2], 0xffff).to_bytes(2, "big")
        image = self.path.with_name("custom.bin")
        image.write_bytes(custom)
        self.run_tool(flash, "--image", str(image), "--write")
        self.assertEqual(self.target.read(), custom)
        self.run_tool(flash, "--write")
        self.assertEqual(self.target.read(), flash.DEFAULT_IMAGE.read_bytes())

    def test_inconsistent_reads_leave_no_backup(self):
        self.target.read = Mock(side_effect=[self.stock, bytes(SIZE)])
        with self.assertRaisesRegex(IOError, "reads differ"):
            self.run_tool(backup)
        self.assertFalse(self.path.exists())

    def test_invalid_backup_blocks_flash_and_recovery(self):
        for tool in (flash, recover):
            for invalid in (None, bytes(SIZE)):
                if invalid is not None:
                    self.path.write_bytes(invalid)
                with self.assertRaises(SystemExit), redirect_stderr(io.StringIO()):
                    self.run_tool(tool, "--write")
                if invalid is not None:
                    self.path.unlink()
        self.usb.reboot.assert_not_called()
        self.assertEqual(self.target.read(), self.stock)

    def test_existing_backup_is_preserved(self):
        self.path.write_bytes(b"existing")
        with self.assertRaises(FileExistsError):
            backup.save_backup(self.path, self.stock)
        self.assertEqual(self.path.read_bytes(), b"existing")

    def test_unknown_installed_image(self):
        self.path.write_bytes(self.stock)
        self.target.memory[:] = bytes(SIZE)
        with self.assertRaisesRegex(RuntimeError, "Unrecognized"):
            self.run_tool(flash, "--write")
        self.assertEqual(self.target.read(), bytes(SIZE))
        self.usb.reboot.assert_not_called()

    def test_failed_readback_stays_in_bootloader(self):
        self.path.write_bytes(self.stock)
        self.target.write = Mock()
        with self.assertRaisesRegex(IOError, "Readback mismatch"):
            self.run_tool(flash, "--write")
        self.assertEqual(self.target.memory[0], 0xff)
        self.usb.reboot.assert_not_called()


if __name__ == "__main__":
    unittest.main()
