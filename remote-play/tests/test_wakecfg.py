"""The C transform used on the Wii must produce exactly what tools/nwc24msg.py does."""
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAIN = """
#include <stdio.h>
#include "cfg.h"
int main(void) {
    unsigned char cfg[CFG_SIZE];
    if (fread(cfg, 1, CFG_SIZE, stdin) != CFG_SIZE) return 2;
    if (cfg_apply(cfg, "http://192.168.1.15:8080")) return 1;
    fwrite(cfg, 1, CFG_SIZE, stdout);
    return 0;
}
"""


def sample() -> bytes:
    """A made-up configuration with a correct checksum."""
    d = bytearray(0x400)
    d[:4] = b"WcCf"
    struct.pack_into(">I", d, 4, 8)
    for i in range(5):
        url = b"https://example.invalid/cgi-bin/page%d.cgi" % i
        d[0x9C + i * 0x80:0x9C + i * 0x80 + len(url)] = url
    struct.pack_into(">I", d, 0x3FC, sum(struct.unpack(">255I", d[:0x3FC])) & 0xFFFFFFFF)
    return bytes(d)


@unittest.skipUnless(shutil.which("cc"), "needs a C compiler")
class WakeCfgTests(unittest.TestCase):
    def test_c_matches_python_tool(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "main.c").write_text(MAIN)
            src = ROOT / "wii-wakecfg" / "source"
            subprocess.run(["cc", "-Wall", "-Werror", "-I", str(src), str(tmp / "main.c"),
                            str(src / "cfg.c"), "-o", str(tmp / "t")], check=True)
            got = subprocess.run([str(tmp / "t")], input=sample(), capture_output=True, check=True).stdout

            cfg = tmp / "nwc24msg.cfg"
            cfg.write_bytes(sample())
            tool = [sys.executable, str(ROOT / "tools" / "nwc24msg.py")]
            for slot, page in ((1, "check"), (2, "receive"), (3, "delete")):
                subprocess.run(tool + ["set-url", str(cfg), str(slot),
                                       f"http://192.168.1.15:8080/cgi-bin/{page}.cgi"],
                               check=True, capture_output=True)
            subprocess.run(tool + ["set-wakeup", str(cfg), "1"], check=True, capture_output=True)
            self.assertEqual(got, cfg.read_bytes())

            bad = bytearray(sample())
            bad[0x100] ^= 1
            self.assertEqual(subprocess.run([str(tmp / "t")], input=bytes(bad),
                                            capture_output=True).returncode, 1)


if __name__ == "__main__":
    unittest.main()
