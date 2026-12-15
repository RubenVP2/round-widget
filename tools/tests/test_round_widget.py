"""Unit and integration tests for round-widget host tooling."""

from __future__ import annotations

import base64
import json
import queue
import struct
import sys
import tempfile
import threading
import unittest
import urllib.request
import zlib
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parents[1]
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from round_widget import demo as demo_mod  # noqa: E402
from round_widget.device import DeviceClient, DeviceError, ProxyClient  # noqa: E402
from round_widget.protocol import (  # noqa: E402
    ScreenAssembler,
    crc16_ccitt,
    parse_line,
    rgb565le_to_png,
)
from round_widget.server import LocalServer  # noqa: E402


class MockSerial:
    """In-memory serial simulator emulating the ESP32-C3 console protocol."""

    def __init__(self, port: str = "MOCK", baudrate: int = 115200) -> None:
        self.port = port
        self.baudrate = baudrate
        self.is_open = True
        self._rx: queue.Queue[bytes] = queue.Queue()
        self.weather = "clear"
        self.face = 0
        self.faces = ["companion", "halo", "eye", "clock", "spectrum", "orbits", "orb"]
        self.cfg = {
            "quiet": 70,
            "onset_level": 250,
            "onset_jump": 200,
            "onset_gap_ms": 180,
            "knock_bands": 12,
            "knock_band_min": 250,
            "whistle_tonal": 550,
            "whistle_level": 150,
            "whistle_lo_hz": 400,
            "whistle_hi_hz": 4500,
            "voice_mod_pct": 32,
            "voice_cent_lo": 120,
            "voice_cent_hi": 620,
            "beat_window_ms": 4200,
            "beat_min": 5,
            "dance_onsets": 5,
            "dance_window_ms": 6000,
            "dance_min_avg": 90,
        }
        # Pre-seed an ESP-IDF boot log line
        self._push("I (123) console: console ready, type help")

    def _push(self, line: str) -> None:
        self._rx.put((line + "\n").encode("utf-8"))

    def readline(self) -> bytes:
        if not self.is_open:
            return b""
        try:
            return self._rx.get(timeout=0.05)
        except queue.Empty:
            return b""

    def write(self, data: bytes) -> int:
        text = data.decode("utf-8").strip()
        req_id = None
        if text.startswith("@"):
            parts = text[1:].split(None, 1)
            req_id = parts[0]
            cmd = parts[1] if len(parts) > 1 else ""
        else:
            cmd = text

        prefix = f"{req_id} " if req_id else ""
        tokens = cmd.split()
        if not tokens:
            self._push(f'@ERR {prefix}{{"code":"bad_cmd","msg":"empty"}}')
            return len(data)

        op = tokens[0]
        # Interleave a firmware log line before the protocol reply
        self._push("I (999) pet: idle -> listen")

        if op == "status":
            self._push(
                f'@OK {prefix}{{"face":"{self.faces[self.face]}","face_index":{self.face},'
                f'"mood":"idle","weather":"{self.weather}","net":"none","heap":115200}}'
            )
        elif op == "weather" and len(tokens) == 2:
            self.weather = tokens[1]
            self._push(f'@OK {prefix}{{"weather":"{self.weather}"}}')
        elif op == "time" and len(tokens) == 2:
            self._push(f'@OK {prefix}{{"time":"{tokens[1]}"}}')
        elif op == "face":
            if len(tokens) > 1 and tokens[1].isdigit():
                self.face = int(tokens[1]) % len(self.faces)
            else:
                self.face = (self.face + 1) % len(self.faces)
            self._push(f'@OK {prefix}{{"face":"{self.faces[self.face]}","face_index":{self.face}}}')
        elif op in ("sneeze", "yawn", "clock", "sleep", "wink", "scene"):
            sc = tokens[1] if op == "scene" and len(tokens) > 1 else op
            self._push(f'@EVT {{"t":1000,"type":"scene","name":"{sc}"}}')
            self._push(f'@OK {prefix}{{"scene":"{sc}"}}')
        elif op == "btn" and len(tokens) >= 2:
            self._push(f'@OK {prefix}{{"btn":"{tokens[1]}"}}')
        elif op == "led":
            rgb = tokens[1] if len(tokens) > 1 else "#000000"
            self._push(f'@OK {prefix}{{"override":true,"rgb":"{rgb}"}}')
        elif op == "sfx":
            self._push(f'@OK {prefix}{{"sfx":"{tokens[1] if len(tokens) > 1 else "chirp"}"}}')
        elif op == "audio":
            if len(tokens) >= 2 and tokens[1] == "snap":
                bands = ",".join(["100"] * 24)
                self._push(
                    f'@OK {prefix}{{"t":1000,"level":120,"avg":80,"kind":"voice",'
                    f'"pitch_hz":0,"centroid":300,"tonal":120,"angle":180,"glow":200,"bands":[{bands}]}}'
                )
            elif len(tokens) >= 3 and tokens[1] == "cfg" and tokens[2] == "get":
                self._push(f"@OK {prefix}{json.dumps(self.cfg)}")
            elif len(tokens) >= 5 and tokens[1] == "cfg" and tokens[2] == "set":
                it = iter(tokens[3:])
                for k, v in zip(it, it):
                    self.cfg[k] = int(v)
                self._push(f"@OK {prefix}{json.dumps(self.cfg)}")
            elif len(tokens) >= 3 and tokens[1] == "cfg" and tokens[2] == "save":
                self._push(f'@OK {prefix}{{"saved":true}}')
            elif len(tokens) >= 3 and tokens[1] == "stream":
                self._push(f'@OK {prefix}{{"stream":false,"hz":0}}')
            else:
                self._push(f'@ERR {prefix}{{"code":"bad_arg","msg":"unknown audio subcommand"}}')
        elif op == "screen":
            self._push(f'@SCR_BEGIN {prefix}{{"w":240,"h":240,"fmt":"rgb565le"}}')
            # Emit 120 2-row strips with cyan pixel 0x3FE6FF -> RGB565 0x3F3F
            row_bytes = struct.pack("<240H", *([0x3F3F] * 240)) * 2
            crc = crc16_ccitt(row_bytes)
            b64 = base64.b64encode(row_bytes).decode("ascii")
            for y in range(0, 240, 2):
                self._push(f"@SCR_STRIP x=0 y={y} w=240 h=2 crc={crc:04x} d={b64}")
            self._push(f'@SCR_END {prefix}{{"strips":120,"ms":45}}')
            self._push(f'@OK {prefix}{{"w":240,"h":240,"strips":120,"ms":45}}')
        else:
            self._push(f'@ERR {prefix}{{"code":"unknown_cmd","msg":"type help"}}')
        return len(data)


class BadCrcMockSerial(MockSerial):
    def write(self, data: bytes) -> int:
        text = data.decode("utf-8").strip()
        if text.endswith("screen"):
            req_id = text[1:].split(None, 1)[0] if text.startswith("@") else ""
            prefix = f"{req_id} " if req_id else ""
            self._push(f'@SCR_BEGIN {prefix}{{"w":240,"h":240,"fmt":"rgb565le"}}')
            row_bytes = struct.pack("<240H", *([0x3F3F] * 240)) * 2
            b64 = base64.b64encode(row_bytes).decode("ascii")
            # First strip has bad CRC, second strip follows immediately
            self._push(f"@SCR_STRIP x=0 y=0 w=240 h=2 crc=0000 d={b64}")
            self._push(f"@SCR_STRIP x=0 y=2 w=240 h=2 crc={crc16_ccitt(row_bytes):04x} d={b64}")
            self._push(f'@SCR_END {prefix}{{"strips":2,"ms":1}}')
            self._push(f'@OK {prefix}{{"w":240,"h":240,"strips":2,"ms":1}}')
            return len(data)
        return super().write(data)

    def flush(self) -> None:
        return

    def close(self) -> None:
        self.is_open = False


def _decode_png_ihdr(png: bytes) -> tuple[int, int, int, int]:
    assert png.startswith(b"\x89PNG\r\n\x1a\n")
    length, tag = struct.unpack(">I4s", png[8:16])
    assert tag == b"IHDR" and length == 13
    w, h, bit_depth, color_type, _, _, _ = struct.unpack(">IIBBBBB", png[16:29])
    return w, h, bit_depth, color_type


class ProtocolTests(unittest.TestCase):
    def test_crc16_ccitt_standard_vector(self) -> None:
        self.assertEqual(crc16_ccitt(b"123456789"), 0x29B1)

    def test_parse_lines(self) -> None:
        ok = parse_line('@c1 {"mood":"idle"}')
        self.assertEqual(ok["kind"], "log")  # missing @OK
        ok = parse_line('@OK c1 {"mood":"idle"}')
        self.assertEqual(ok["kind"], "ok")
        self.assertEqual(ok["id"], "c1")
        self.assertEqual(ok["data"]["mood"], "idle")

        err = parse_line('@ERR c2 {"code":"bad_arg","msg":"oops"}')
        self.assertEqual(err["kind"], "err")
        self.assertEqual(err["data"]["code"], "bad_arg")

        aud = parse_line("@AUD t=100 lvl=50 avg=40 cls=whistle pitch=1200 cent=500 ton=700 ang=90 glow=300 b=1,2,3")
        self.assertEqual(aud["kind"], "aud")
        self.assertEqual(aud["data"]["cls"], "whistle")
        self.assertEqual(aud["data"]["b"], [1, 2, 3])

        log = parse_line("I (400) pet: idle -> listen")
        self.assertEqual(log["kind"], "log")

    def test_screen_assembler_crc_and_png(self) -> None:
        asm = ScreenAssembler()
        asm.begin({"w": 4, "h": 4, "fmt": "rgb565le"})
        strip = struct.pack("<8H", *([0xF800] * 8))  # 4x2 pure red
        asm.add_strip({"x": 0, "y": 0, "w": 4, "h": 2, "crc": crc16_ccitt(strip), "raw": strip})
        with self.assertRaises(ValueError):
            asm.add_strip({"x": 0, "y": 2, "w": 4, "h": 2, "crc": 0x0000, "raw": strip})
        asm.add_strip({"x": 0, "y": 2, "w": 4, "h": 2, "crc": crc16_ccitt(strip), "raw": strip})
        raw = asm.finish()
        self.assertEqual(len(raw), 32)

        png_rgb = rgb565le_to_png(raw, 4, 4, round_mask=False)
        self.assertEqual(_decode_png_ihdr(png_rgb), (4, 4, 8, 2))
        png_rgba = rgb565le_to_png(raw, 4, 4, round_mask=True)
        self.assertEqual(_decode_png_ihdr(png_rgba), (4, 4, 8, 6))


class DeviceAndServerTests(unittest.TestCase):
    def test_device_client_commands_and_screenshot(self) -> None:
        with DeviceClient("MOCK", serial_factory=lambda p, b: MockSerial(p, b)) as dev:
            st = dev.command("status")
            self.assertEqual(st["face"], "companion")
            res = dev.command("weather rain")
            self.assertEqual(res["weather"], "rain")
            cfg = dev.command("audio cfg set whistle_tonal 610")
            self.assertEqual(cfg["whistle_tonal"], 610)
            with self.assertRaises(DeviceError) as ctx:
                dev.command("bogus")
            self.assertEqual(ctx.exception.code, "unknown_cmd")

            png, meta = dev.screenshot(round_mask=True)
            self.assertEqual(meta["strips"], 120)
            self.assertEqual(_decode_png_ihdr(png), (240, 240, 8, 6))

            # Verify corner pixel is transparent (alpha=0) and center pixel is opaque
            idat_chunks = []
            pos = 8
            while pos < len(png):
                ln, tag = struct.unpack(">I4s", png[pos : pos + 8])
                if tag == b"IDAT":
                    idat_chunks.append(png[pos + 8 : pos + 8 + ln])
                pos += 12 + ln
            decompressed = zlib.decompress(b"".join(idat_chunks))
            stride = 1 + 240 * 4
            corner_alpha = decompressed[1 + 3]
            center_alpha = decompressed[120 * stride + 1 + 120 * 4 + 3]
            self.assertEqual(corner_alpha, 0)
            self.assertEqual(center_alpha, 255)

    def test_corrupted_strip_preserves_first_crc_error(self) -> None:
        with DeviceClient("MOCK", serial_factory=lambda p, b: BadCrcMockSerial(p, b)) as dev:
            with self.assertRaises(DeviceError) as ctx:
                dev.screenshot()
            self.assertEqual(ctx.exception.code, "strip_error")
            self.assertIn("CRC mismatch", str(ctx.exception))

    def test_demo_runner_text_and_json(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            demo_txt = tmp_path / "test.demo"
            demo_txt.write_text(
                "# test\n0.0s weather storm\n0.01s screenshot s1.png --round\n0.02s scene sneeze\n",
                encoding="utf-8",
            )
            demo_json = tmp_path / "test.json"
            demo_json.write_text(
                json.dumps(
                    {
                        "name": "jtest",
                        "steps": [
                            {"at": 0.0, "cmd": "face 2"},
                            {"at": 0.01, "screenshot": "s2.png", "round": False},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            out_jsonl = tmp_path / "run.jsonl"
            with DeviceClient("MOCK", serial_factory=lambda p, b: MockSerial(p, b)) as dev:
                res1 = demo_mod.run_demo(
                    dev,
                    demo_txt,
                    out_jsonl=out_jsonl,
                    screenshots_dir=tmp_path,
                    sleep_fn=lambda _: None,
                )
                self.assertEqual(res1["errors"], [])
                self.assertEqual(len(res1["screenshots"]), 1)
                self.assertTrue((tmp_path / "s1.png").is_file())
                self.assertTrue(out_jsonl.is_file())

                res2 = demo_mod.run_demo(
                    dev,
                    demo_json,
                    screenshots_dir=tmp_path,
                    sleep_fn=lambda _: None,
                )
                self.assertEqual(res2["errors"], [])
                self.assertTrue((tmp_path / "s2.png").is_file())

    def test_local_server_and_proxy_client(self) -> None:
        dev = DeviceClient("MOCK", serial_factory=lambda p, b: MockSerial(p, b))
        srv = LocalServer(dev, host="127.0.0.1", port=0)
        srv.start_in_thread()
        try:
            proxy = ProxyClient(srv.url)
            self.assertTrue(proxy.is_alive())

            with urllib.request.urlopen(srv.url + "/", timeout=2.0) as resp:
                html = resp.read().decode("utf-8")
                self.assertIn("round-widget", html)

            st = proxy.command("status")
            self.assertEqual(st["face"], "companion")

            png, meta = proxy.screenshot(round_mask=True)
            self.assertEqual(meta["strips"], 120)
            self.assertEqual(_decode_png_ihdr(png), (240, 240, 8, 6))

            # Audio cfg POST
            req = urllib.request.Request(
                srv.url + "/api/audio/cfg",
                data=json.dumps({"action": "set", "values": {"quiet": 85}}).encode("utf-8"),
                method="POST",
            )
            req.add_header("Content-Type", "application/json")
            with urllib.request.urlopen(req, timeout=2.0) as resp:
                body = json.loads(resp.read().decode("utf-8"))
                self.assertEqual(body["data"]["quiet"], 85)

            # Port release & re-acquire
            rel_req = urllib.request.Request(srv.url + "/api/port/release", data=b"{}", method="POST")
            with urllib.request.urlopen(rel_req, timeout=2.0) as resp:
                self.assertTrue(json.loads(resp.read().decode("utf-8"))["released"])
            self.assertFalse(dev.is_open)

            acq_req = urllib.request.Request(srv.url + "/api/port/acquire", data=b"{}", method="POST")
            with urllib.request.urlopen(acq_req, timeout=2.0) as resp:
                self.assertTrue(json.loads(resp.read().decode("utf-8"))["connected"])
            self.assertTrue(dev.is_open)
        finally:
            srv.stop()


if __name__ == "__main__":
    unittest.main()
