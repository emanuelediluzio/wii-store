"""wii-bootpick starts the channel only for our own WC24 boot order."""
import ctypes
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import nandbootinfo  # noqa: E402

OURS = 0x0001000857525053


class BootPick(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "pick.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-o", so,
                        ROOT / "wii-bootpick/source/pick.c"], check=True)
        cls.c = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def pick(self, data):
        self.assertEqual(len(data), 0x1020)
        return self.c.pick_is_remote(bytes(data))

    def test_ours(self):
        self.assertTrue(self.pick(nandbootinfo.build(OURS)))
        self.assertTrue(self.pick(nandbootinfo.build(OURS, ["x"], apptype=0x81)))

    def test_everything_else_is_a_normal_start(self):
        self.assertFalse(self.pick(bytes(0x1020)))
        self.assertFalse(self.pick(b"\xff" * 0x1020))
        self.assertFalse(self.pick(nandbootinfo.build(OURS, titletype=2)))
        self.assertFalse(self.pick(nandbootinfo.build(0x000100014C554C5A)))
        broken = bytearray(nandbootinfo.build(OURS))
        broken[0x100] ^= 1
        self.assertFalse(self.pick(broken))


if __name__ == "__main__":
    unittest.main()
