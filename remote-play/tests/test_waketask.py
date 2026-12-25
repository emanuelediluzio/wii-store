"""The download list edit touches one free slot and undoes itself."""
import ctypes
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
URL = b"http://192.168.1.15:8080/bootmail"


def sample() -> bytes:
    d = bytearray(0xF800)
    struct.pack_into(">4sIIIHHH", d, 0, b"WcDl", 1, 0, 0, 32, 8, 120)
    for i in range(120):
        struct.pack_into(">HB", d, 0x800 + 512 * i, i, 0xFF)
    for i in (0, 8, 9):
        struct.pack_into(">II", d, 0x80 + 16 * i, 0x48414541, 29966175)
        d[0x802 + 512 * i] = 3
        struct.pack_into(">I", d, 0x830 + 512 * i, 29965000 + i)
    return bytes(d)


class WakeTask(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "task.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-o", so,
                        ROOT / "wii-waketask/source/task.c"], check=True)
        cls.c = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_add_and_remove(self):
        before = sample()
        buf = ctypes.create_string_buffer(before, len(before))
        self.assertTrue(self.c.dl_valid(buf))
        self.assertEqual(self.c.task_add(buf, URL, 2), 10)
        d = buf.raw
        self.assertTrue(self.c.dl_valid(buf))
        for i in range(120):
            if i != 10:
                self.assertEqual(d[0x80 + 16 * i:0x90 + 16 * i], before[0x80 + 16 * i:0x90 + 16 * i])
                self.assertEqual(d[0x800 + 512 * i:0xA00 + 512 * i], before[0x800 + 512 * i:0xA00 + 512 * i])
        self.assertEqual(struct.unpack_from(">IIIB", d, 0x80 + 160), (0x57525053, 29965009, 0, 0xC0))
        e = d[0x800 + 5120:0xA00 + 5120]
        self.assertEqual(struct.unpack(">HBBIIQHHHHHHi", e[:0x24]),
                         (10, 2, 0xC0, 4, 0x57525053, 0x0001000857525053, 0x4842, 0, 0x7FFF, 0, 2, 5, 0))
        self.assertEqual(e[0xB4:0x1A0].rstrip(b"\0"), URL)
        self.assertEqual(self.c.task_add(buf, URL, 2), 10)  # again: same slot
        self.assertEqual(self.c.task_remove(buf, URL), 10)
        self.assertEqual(buf.raw, before)
        self.assertEqual(self.c.task_remove(buf, URL), -1)

    def test_rejects_other_files(self):
        self.assertFalse(self.c.dl_valid(ctypes.create_string_buffer(0xF800)))


if __name__ == "__main__":
    unittest.main()
