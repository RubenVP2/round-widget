"""Console protocol parser, CRC16, strip assembler, and pure-Python PNG encoder."""

from __future__ import annotations

import base64
import json
import struct
import zlib
from dataclasses import dataclass, field
from typing import Any, Dict, Optional, Set


def crc16_ccitt(data: bytes) -> int:
    """CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF)."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def _split_id_and_json(rest: str) -> tuple[Optional[str], Dict[str, Any]]:
    rest = rest.strip()
    if not rest:
        return None, {}
    if rest.startswith("{"):
        return None, json.loads(rest)
    parts = rest.split(None, 1)
    if len(parts) == 2 and parts[1].lstrip().startswith("{"):
        return parts[0], json.loads(parts[1])
    if len(parts) == 1:
        return parts[0], {}
    raise ValueError(f"Expected JSON payload: {rest!r}")


def _parse_kv_line(rest: str) -> Dict[str, Any]:
    out: Dict[str, Any] = {}
    for tok in rest.strip().split():
        if "=" not in tok:
            continue
        k, v = tok.split("=", 1)
        if k == "b":
            out[k] = [int(x) for x in v.split(",") if x != ""]
        elif k in ("cls", "d"):
            out[k] = v
        elif k == "crc":
            out[k] = int(v, 16)
        else:
            try:
                out[k] = int(v)
            except ValueError:
                out[k] = v
    return out


def parse_line(line: str) -> Dict[str, Any]:
    """Classify one serial line into @OK, @ERR, @EVT, @AUD, @SCR_*, or log."""
    raw = line.rstrip("\r\n")
    stripped = raw.strip()
    if not stripped.startswith("@"):
        return {"kind": "log", "text": raw, "raw": raw}

    try:
        head, _, rest = stripped.partition(" ")
        if head == "@OK":
            req_id, data = _split_id_and_json(rest)
            return {"kind": "ok", "id": req_id, "data": data, "raw": raw}
        if head == "@ERR":
            req_id, data = _split_id_and_json(rest)
            return {"kind": "err", "id": req_id, "data": data, "raw": raw}
        if head == "@EVT":
            _, data = _split_id_and_json(rest)
            return {"kind": "evt", "data": data, "raw": raw}
        if head == "@AUD":
            kv = _parse_kv_line(rest)
            return {"kind": "aud", "data": kv, "raw": raw}
        if head == "@SCR_BEGIN":
            req_id, data = _split_id_and_json(rest)
            return {"kind": "scr_begin", "id": req_id, "data": data, "raw": raw}
        if head == "@SCR_END":
            req_id, data = _split_id_and_json(rest)
            return {"kind": "scr_end", "id": req_id, "data": data, "raw": raw}
        if head == "@SCR_STRIP":
            kv = _parse_kv_line(rest)
            b64 = kv.pop("d", "")
            payload = base64.b64decode(b64, validate=True)
            kv["raw"] = payload
            return {"kind": "scr_strip", "data": kv, "raw": raw}
    except Exception as exc:
        return {"kind": "log", "text": raw, "raw": raw, "parse_error": str(exc)}

    return {"kind": "log", "text": raw, "raw": raw}


@dataclass
class ScreenAssembler:
    width: int = 240
    height: int = 240
    fmt: str = "rgb565le"
    active: bool = False
    strips: int = 0
    rows_seen: Set[int] = field(default_factory=set)
    buf: bytearray = field(default_factory=bytearray)

    def begin(self, meta: Dict[str, Any]) -> None:
        self.width = int(meta.get("w", 240))
        self.height = int(meta.get("h", 240))
        self.fmt = str(meta.get("fmt", "rgb565le"))
        self.buf = bytearray(self.width * self.height * 2)
        self.rows_seen.clear()
        self.strips = 0
        self.active = True

    def add_strip(self, strip: Dict[str, Any]) -> None:
        if not self.active:
            raise ValueError("Received @SCR_STRIP before @SCR_BEGIN")
        x = int(strip["x"])
        y = int(strip["y"])
        w = int(strip["w"])
        h = int(strip["h"])
        expected_crc = int(strip["crc"])
        raw = strip["raw"]

        if x < 0 or y < 0 or w <= 0 or h <= 0:
            raise ValueError(f"Invalid strip geometry: x={x}, y={y}, w={w}, h={h}")
        if x + w > self.width or y + h > self.height:
            raise ValueError(f"Strip out of bounds: ({x},{y}) {w}x{h} vs {self.width}x{self.height}")
        if len(raw) != w * h * 2:
            raise ValueError(f"Strip length mismatch: got {len(raw)}, expected {w * h * 2}")

        actual_crc = crc16_ccitt(raw)
        if actual_crc != expected_crc:
            raise ValueError(f"Strip CRC mismatch at y={y}: got {actual_crc:04x}, expected {expected_crc:04x}")

        row_bytes = w * 2
        dst_stride = self.width * 2
        for r in range(h):
            src_off = r * row_bytes
            dst_off = (y + r) * dst_stride + x * 2
            self.buf[dst_off : dst_off + row_bytes] = raw[src_off : src_off + row_bytes]
            self.rows_seen.add(y + r)
        self.strips += 1

    def finish(self, meta: Optional[Dict[str, Any]] = None) -> bytes:
        if not self.active:
            raise ValueError("Received @SCR_END without @SCR_BEGIN")
        self.active = False
        if len(self.rows_seen) < self.height:
            missing = self.height - len(self.rows_seen)
            raise ValueError(f"Incomplete frame: {missing} rows missing")
        return bytes(self.buf)


def _png_chunk(tag: bytes, payload: bytes) -> bytes:
    return (
        struct.pack(">I", len(payload))
        + tag
        + payload
        + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
    )


def rgb565le_to_png(
    raw: bytes,
    width: int = 240,
    height: int = 240,
    round_mask: bool = False,
) -> bytes:
    """Convert raw RGB565 little-endian buffer into PNG bytes using stdlib only."""
    expected = width * height * 2
    if len(raw) != expected:
        raise ValueError(f"Expected {expected} bytes for {width}x{height} RGB565, got {len(raw)}")

    pixels = struct.unpack(f"<{width * height}H", raw)
    color_type = 6 if round_mask else 2  # RGBA or RGB

    scanlines = bytearray()
    cx = width / 2.0
    cy = height / 2.0
    r2 = (min(width, height) / 2.0) ** 2

    idx = 0
    for y in range(height):
        scanlines.append(0)  # filter type 0 (None)
        dy2 = (y + 0.5 - cy) ** 2
        for x in range(width):
            v = pixels[idx]
            idx += 1
            r5 = (v >> 11) & 0x1F
            g6 = (v >> 5) & 0x3F
            b5 = v & 0x1F
            r = (r5 << 3) | (r5 >> 2)
            g = (g6 << 2) | (g6 >> 4)
            b = (b5 << 3) | (b5 >> 2)
            if round_mask:
                inside = ((x + 0.5 - cx) ** 2 + dy2) <= r2
                scanlines.extend((r, g, b, 255 if inside else 0))
            else:
                scanlines.extend((r, g, b))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0)
    idat = zlib.compress(bytes(scanlines), level=6)
    return b"".join(
        (
            b"\x89PNG\r\n\x1a\n",
            _png_chunk(b"IHDR", ihdr),
            _png_chunk(b"IDAT", idat),
            _png_chunk(b"IEND", b""),
        )
    )
