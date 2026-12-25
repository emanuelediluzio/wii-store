"""Tests for everything that runs without a Wii.  python3 -m unittest discover tests"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "sync"))
sys.path.insert(0, str(ROOT / "launcher"))

import client                      # noqa: E402
import remote_play                 # noqa: E402
import sync_server                 # noqa: E402
from store import Store            # noqa: E402

TID = "00010000/52544553"          # RTES
GC = "gc/" + b"GTSE".hex()


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)

        class Quiet(sync_server.Handler):
            store = Store(self.tmp / "store")

            def log_message(self, *a):
                pass

        self.store = Quiet.store
        self.httpd = ThreadingHTTPServer(("127.0.0.1", 0), Quiet)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.addCleanup(self.httpd.server_close)
        self.addCleanup(self.httpd.shutdown)
        self.url = f"http://127.0.0.1:{self.httpd.server_port}"
        self.srv = client.Server(self.url)

    def save(self, device: str, text: str) -> Path:
        p = self.tmp / device / "nand" / "title" / TID / "data" / "save.bin"
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)
        return p

    def save_path(self, device: str) -> Path:
        return self.tmp / device / "nand" / "title" / TID / "data" / "save.bin"

    def pysync(self, device: str) -> dict:
        nand = self.tmp / device / "nand"
        nand.mkdir(parents=True, exist_ok=True)
        return client.sync(self.srv, device, nand, self.tmp / device / "bk",
                           log=lambda *_: None, cards=self.tmp / device / "cards")

    def status(self):
        return self.srv.get_json("/api/v1/status")


class SyncTests(Base):
    def test_round_trip_and_cards(self):
        a = self.save("wii", "one")
        (self.tmp / "wii" / "cards").mkdir()
        (self.tmp / "wii" / "cards" / "GTSE.USA.raw").write_bytes(b"card" * 100)
        self.assertEqual(self.pysync("wii"), {TID: "uploaded", GC: "uploaded"})
        self.pysync("dolphin")
        b = self.tmp / "dolphin" / "nand" / "title" / TID / "data" / "save.bin"
        self.assertEqual(b.read_text(), "one")
        self.assertEqual((self.tmp / "dolphin" / "cards" / "GTSE.USA.raw").read_bytes(), b"card" * 100)
        b.write_text("two")
        self.pysync("dolphin")
        self.pysync("wii")
        self.assertEqual(a.read_text(), "two")

    def _conflict(self):
        self.save("wii", "base")
        self.pysync("wii")
        self.pysync("dolphin")
        self.save("wii", "from-wii")
        self.save("dolphin", "from-dolphin")
        self.pysync("wii")
        self.assertIn("conflict", self.pysync("dolphin")[TID])
        self.pysync("dolphin")      # retrying must not pile up copies
        t = self.status()["titles"][TID]
        self.assertEqual(len(t["conflicts"]), 1)
        return t

    def _resolve_then_check(self, version, expected):
        self.srv.post(f"/api/v1/titles/{TID}/resolve", {"version": version})
        self.pysync("dolphin")
        self.pysync("wii")
        for dev in ("wii", "dolphin"):
            self.assertEqual((self.tmp / dev / "nand" / "title" / TID / "data" / "save.bin").read_text(), expected)
        self.assertEqual(self.status()["titles"][TID]["conflicts"], [])

    def test_conflict_keep_server(self):
        t = self._conflict()
        self._resolve_then_check(t["head"], "from-wii")

    def test_conflict_keep_copy(self):
        t = self._conflict()
        self._resolve_then_check(t["conflicts"][0]["version"], "from-dolphin")

    def test_standby_only_after_remote_wake(self):
        self.assertFalse(self.srv.post("/api/v1/devices/wii/done", {})["standby"])
        self.store.wake_requested()
        self.assertFalse(self.srv.post("/api/v1/devices/dolphin/done", {})["standby"])
        self.assertTrue(self.srv.post("/api/v1/devices/wii/done", {})["standby"])
        self.assertFalse(self.srv.post("/api/v1/devices/wii/done", {})["standby"])

    def test_wake_arms_the_real_wake_server(self):
        port = 18000 + os.getpid() % 1000
        proc = subprocess.Popen(
            [sys.executable, str(ROOT / "server" / "wii_wake_server.py"), "--friend-code", "0" * 16,
             "--host", "127.0.0.1", "--port", str(port), "--state", str(self.tmp / "wake.json")],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.addCleanup(proc.wait)
        self.addCleanup(proc.terminate)
        for _ in range(50):
            try:
                urllib.request.urlopen(f"http://127.0.0.1:{port}/status")
                break
            except OSError:
                time.sleep(0.1)
        self.httpd.RequestHandlerClass.wake_url = f"http://127.0.0.1:{port}"
        self.assertTrue(self.srv.post("/api/v1/wake", {})["ok"])
        self.assertIn('"armed": true', urllib.request.urlopen(f"http://127.0.0.1:{port}/status").read().decode())
        self.assertTrue(self.srv.post("/api/v1/devices/wii/done", {})["standby"])

    def test_cross_site_post_refused(self):
        req = urllib.request.Request(self.url + "/api/v1/wake", data=b"{}",
                                     headers={"Content-Type": "text/plain"})
        with self.assertRaises(urllib.error.HTTPError) as e:
            urllib.request.urlopen(req)
        self.assertEqual(e.exception.code, 415)


def disc(path: Path, gid: str, gamecube=False) -> Path:
    h = bytearray(0x440)
    h[:6] = gid.encode()
    off, magic = (0x1C, 0xC2339F3D) if gamecube else (0x18, 0x5D1C9EA3)
    h[off:off + 4] = magic.to_bytes(4, "big")
    h[0x20:0x24] = b"Test"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(h)
    return path


class LauncherTests(Base):
    """A fake Dolphin appends to the save it is given, like playing would."""

    def fake_dolphin(self) -> str:
        exe = self.tmp / "dolphin.py"
        exe.write_text(f"""#!{sys.executable}
import sys, pathlib
a = sys.argv
card = [x for x in a if x.startswith("Dolphin.Core.MemcardAPath=")]
f = pathlib.Path(card[0].split("=", 1)[1]) if card else \\
    pathlib.Path(a[a.index("-u") + 1], "Wii/title/{TID}/data/save.bin")
f.write_bytes(f.read_bytes() + b"+played")
""")
        exe.chmod(0o755)
        return str(exe)

    def run_play(self, gid, gamecube):
        game = remote_play.read_disc(disc(self.tmp / "lib" / f"{gid}.iso", gid, gamecube))
        cfg = remote_play.Config(self.url, self.tmp / "user", self.fake_dolphin(), wake=False)
        remote_play.play(cfg, game, remote_play.Terminal())

    def test_play_uploads_wii_save(self):
        self.save("wii", "w")
        self.pysync("wii")
        self.run_play("RTESAA", False)
        self.pysync("wii")
        self.assertEqual(self.save_path("wii").read_text(), "w+played")

    def test_play_uploads_memory_card(self):
        card = self.tmp / "wii" / "cards" / "GTSE.USA.raw"
        card.parent.mkdir(parents=True)
        card.write_bytes(b"c")
        self.pysync("wii")
        self.run_play("GTSEAA", True)
        self.pysync("wii")
        self.assertEqual(card.read_bytes(), b"c+played")

    def test_window_needs_the_token(self):
        import window
        cfg = remote_play.Config(self.url, self.tmp / "user", "true", wake=False)
        httpd, url, _ = window.make_server(cfg, {}, self.url)
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        self.addCleanup(httpd.server_close)
        self.addCleanup(httpd.shutdown)
        self.assertEqual(urllib.request.urlopen(url + "games").status, 200)
        for bad in (urllib.request.Request(f"http://127.0.0.1:{httpd.server_port}/x/games"),
                    urllib.request.Request(url + "games", headers={"Host": "evil.example"})):
            with self.assertRaises(urllib.error.HTTPError):
                urllib.request.urlopen(bad)


class WiiSyncHostTests(Base):
    """The homebrew's C sync logic, compiled for this computer."""

    @classmethod
    def setUpClass(cls):
        cls.build = Path(tempfile.mkdtemp())
        src = ROOT / "wii-sync" / "source"
        cls.exe = cls.build / "wii_sync_host"
        subprocess.run(["cc", "-std=gnu99", "-g", "-Wall", "-fsanitize=address,undefined", "-I", str(src),
                        *[str(src / f) for f in ("sync.c", "saves.c", "cards.c", "sha1.c", "ws_json.c")],
                        str(ROOT / "tests" / "host" / "backend.c"), "-o", str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.build)

    def wiisync(self) -> str:
        w = self.tmp / "wii"
        for d in ("nand", "usb", "sd", "bk"):
            (w / d).mkdir(parents=True, exist_ok=True)
        r = subprocess.run([str(self.exe), self.url, str(w / "nand"), f"{w}/usb/", f"{w}/sd/", str(w / "bk")],
                           capture_output=True, text=True, timeout=60,
                           env={"ASAN_OPTIONS": "detect_leaks=0"})
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.strip().splitlines()[-1]

    def test_c_client_against_the_real_server(self):
        a = self.save("wii", "x" * 70000)
        card = self.tmp / "wii" / "usb" / "saves" / "GTSE.raw"
        card.parent.mkdir(parents=True)
        card.write_bytes(bytes(range(256)) * 512)
        (self.tmp / "wii" / "usb" / "wbfs" / "My \"Game\" [RTESAA]").mkdir(parents=True)
        self.assertIn("up=2 down=0", self.wiisync())
        self.assertEqual(self.status()["games"]["wii"][0], {"id": "RTESAA", "title": "My Game", "platform": "wii"})
        self.assertIn("up=0 down=0 conflicts=0", self.wiisync())

        self.pysync("dolphin")
        self.save("dolphin", "played in dolphin")
        dcard = self.tmp / "dolphin" / "cards" / "GTSE.USA.raw"
        dcard.write_bytes(b"\x01" * 4096)
        self.pysync("dolphin")
        self.store.wake_requested()
        self.assertIn("up=0 down=2 conflicts=0 skipped=0 errors=0 standby=1", self.wiisync())
        self.assertEqual(a.read_text(), "played in dolphin")
        self.assertEqual(card.read_bytes(), b"\x01" * 4096)
        self.assertTrue(list((self.tmp / "wii" / "bk").iterdir()), "old card kept")

        a.write_text("wii side")
        self.save("dolphin", "dolphin side")
        self.pysync("dolphin")
        self.assertIn("conflicts=1", self.wiisync())
        self.assertEqual(a.read_text(), "wii side")

    def test_sha1_matches(self):
        for n in (0, 55, 56, 63, 64, 1000):
            self.save("wii", "a" * n)
            self.wiisync()
            self.assertTrue(self.store.has_blob(hashlib.sha1(b"a" * n).hexdigest()), n)


class ChannelTests(unittest.TestCase):
    def test_wad_decrypts_back_to_the_dol(self):
        try:
            sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
            import make_channel as mc
        except ImportError:
            self.skipTest("cryptography not installed")
        import struct
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
        common, dol = bytes(range(16)), b"d" * 1000
        wad = mc.build_wad(b"C" * 0xA00, bytes(0x2A4), bytes(0x208), dol, common)
        up = lambda n: (n + 63) & ~63
        certs, tik_len, tmd_len, data_len = (struct.unpack(">I", wad[o:o + 4])[0] for o in (8, 16, 20, 24))
        tik = wad[64 + up(certs):][:tik_len]
        tmd = wad[64 + up(certs) + up(tik_len):][:tmd_len]
        data = wad[64 + up(certs) + up(tik_len) + up(tmd_len):][:data_len]
        cbc = lambda k, iv, d: Cipher(algorithms.AES(k), modes.CBC(iv)).decryptor().update(d)
        key = cbc(common, tik[0x1DC:0x1E4] + bytes(8), tik[0x1BF:0x1CF])
        self.assertEqual(cbc(key, bytes(16), data)[:len(dol)], dol)
        for blob in (tik, tmd):
            self.assertEqual(hashlib.sha1(blob[0x140:]).digest()[0], 0)
        self.assertEqual(tmd[0x1F4:0x208], hashlib.sha1(dol).digest())


if __name__ == "__main__":
    unittest.main()
