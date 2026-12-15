"""Serial device client and HTTP proxy client for round-widget."""

from __future__ import annotations

import itertools
import json
import queue
import threading
import time
import urllib.error
import urllib.request
from dataclasses import dataclass, field
from typing import Any, Callable, Dict, Optional, Set, Tuple

from .protocol import ScreenAssembler, parse_line, rgb565le_to_png


class DeviceError(RuntimeError):
    def __init__(self, message: str, code: str = "device_error") -> None:
        super().__init__(message)
        self.code = code


@dataclass
class _PendingRequest:
    req_id: str
    event: threading.Event = field(default_factory=threading.Event)
    result: Optional[Dict[str, Any]] = None
    error: Optional[Dict[str, Any]] = None
    is_screen: bool = False
    assembler: Optional[ScreenAssembler] = None
    screen_raw: Optional[bytes] = None
    screen_meta: Optional[Dict[str, Any]] = None


class DeviceClient:
    """Thread-safe serial client speaking the @OK/@ERR/@EVT/@AUD/@SCR_* protocol."""

    def __init__(
        self,
        port: str,
        baudrate: int = 115200,
        serial_factory: Optional[Callable[..., Any]] = None,
        auto_open: bool = True,
    ) -> None:
        self.port = port
        self.baudrate = baudrate
        self._serial_factory = serial_factory
        self._ser: Any = None
        self._io_lock = threading.Lock()
        self._write_lock = threading.Lock()
        self._pending_lock = threading.Lock()
        self._pending: Dict[str, _PendingRequest] = {}
        self._active_screen_id: Optional[str] = None
        self._sub_lock = threading.Lock()
        self._subscribers: Set[queue.Queue] = set()
        self._id_counter = itertools.count(1)
        self._stop_event = threading.Event()
        self._thread: Optional[threading.Thread] = None
        self.last_aud: Optional[Dict[str, Any]] = None
        self.last_evt: Optional[Dict[str, Any]] = None

        if auto_open:
            self.open()

    @property
    def is_open(self) -> bool:
        return self._ser is not None and bool(getattr(self._ser, "is_open", True))

    def open(self) -> None:
        with self._io_lock:
            if self.is_open:
                return
            if self._serial_factory is not None:
                self._ser = self._serial_factory(self.port, self.baudrate)
            else:
                import serial

                ser = serial.Serial()
                ser.port = self.port
                ser.baudrate = self.baudrate
                ser.timeout = 0.1
                ser.write_timeout = 1.0
                ser.rtscts = False
                ser.dsrdtr = False
                ser.dtr = False
                ser.rts = False
                ser.open()
                if hasattr(ser, "set_buffer_size"):
                    try:
                        ser.set_buffer_size(rx_size=131072, tx_size=16384)
                    except Exception:
                        pass
                self._ser = ser

            self._stop_event.clear()
            self._thread = threading.Thread(
                target=self._reader_loop,
                name="rw-serial-reader",
                daemon=True,
            )
            self._thread.start()

    def close(self) -> None:
        if self.is_open:
            try:
                self.send_raw("audio stream off")
            except Exception:
                pass
        self._stop_event.set()
        if self._thread is not None and self._thread.is_alive():
            self._thread.join(timeout=1.5)
        self._thread = None
        with self._io_lock:
            if self._ser is not None:
                try:
                    self._ser.close()
                except Exception:
                    pass
                self._ser = None
        with self._pending_lock:
            for req in self._pending.values():
                req.error = {"code": "closed", "msg": "Serial connection closed"}
                req.event.set()
            self._pending.clear()
            self._active_screen_id = None

    def __enter__(self) -> "DeviceClient":
        self.open()
        return self

    def __exit__(self, exc_type: Any, exc: Any, tb: Any) -> None:
        self.close()

    def subscribe(self, maxsize: int = 256) -> queue.Queue:
        q: queue.Queue = queue.Queue(maxsize=maxsize)
        with self._sub_lock:
            self._subscribers.add(q)
        return q

    def unsubscribe(self, q: queue.Queue) -> None:
        with self._sub_lock:
            self._subscribers.discard(q)

    def _broadcast(self, msg: Dict[str, Any]) -> None:
        with self._sub_lock:
            subs = list(self._subscribers)
        for q in subs:
            try:
                q.put_nowait(msg)
            except queue.Full:
                try:
                    q.get_nowait()
                    q.put_nowait(msg)
                except Exception:
                    pass

    def send_raw(self, line: str) -> None:
        if not self.is_open:
            raise DeviceError("Serial port is not open", code="not_open")
        payload = (line.rstrip("\r\n") + "\n").encode("utf-8")
        with self._write_lock:
            self._ser.write(payload)
            if hasattr(self._ser, "flush"):
                self._ser.flush()

    def _process_line(self, line: str) -> None:
        if not line.strip():
            return
        msg = parse_line(line)
        kind = msg["kind"]

        if kind == "aud":
            self.last_aud = msg["data"]
        elif kind == "evt":
            self.last_evt = msg["data"]

        if kind in ("ok", "err", "scr_begin", "scr_strip", "scr_end"):
            self._handle_protocol_msg(msg)

        if kind != "scr_strip":
            self._broadcast(msg)

    def _reader_loop(self) -> None:
        buf = bytearray()
        while not self._stop_event.is_set():
            ser = self._ser
            if ser is None:
                break
            try:
                if hasattr(ser, "read") and hasattr(ser, "in_waiting"):
                    waiting = ser.in_waiting
                    chunk = ser.read(waiting if waiting > 0 else 1)
                    if not chunk:
                        continue
                    buf.extend(chunk)
                    while b"\n" in buf:
                        idx = buf.index(b"\n")
                        raw_line = bytes(buf[: idx + 1])
                        del buf[: idx + 1]
                        self._process_line(raw_line.decode("utf-8", errors="replace"))
                else:
                    raw_bytes = ser.readline()
                    if not raw_bytes:
                        continue
                    line = (
                        raw_bytes.decode("utf-8", errors="replace")
                        if isinstance(raw_bytes, bytes)
                        else str(raw_bytes)
                    )
                    self._process_line(line)
            except Exception as exc:
                if not self._stop_event.is_set():
                    self._broadcast({"kind": "log", "text": f"[serial error: {exc}]", "raw": ""})
                time.sleep(0.05)

    def _handle_protocol_msg(self, msg: Dict[str, Any]) -> None:
        kind = msg["kind"]
        req_id = msg.get("id")
        with self._pending_lock:
            if kind == "scr_begin":
                target = self._pending.get(req_id) if req_id else None
                if target is None:
                    for cand in self._pending.values():
                        if cand.is_screen:
                            target = cand
                            break
                if target is not None:
                    target.assembler = ScreenAssembler()
                    target.assembler.begin(msg["data"])
                    self._active_screen_id = target.req_id
                return

            if kind == "scr_strip":
                sid = self._active_screen_id
                target = self._pending.get(sid) if sid else None
                if target is not None and target.assembler is not None and target.error is None:
                    try:
                        target.assembler.add_strip(msg["data"])
                    except Exception as exc:
                        target.error = {"code": "strip_error", "msg": str(exc)}
                        target.assembler.active = False
                return

            if kind == "scr_end":
                target = self._pending.get(req_id) if req_id else None
                if target is None and self._active_screen_id:
                    target = self._pending.get(self._active_screen_id)
                if target is not None and target.assembler is not None and target.error is None:
                    try:
                        target.screen_raw = target.assembler.finish(msg["data"])
                        target.screen_meta = msg["data"]
                    except Exception as exc:
                        target.error = {"code": "screen_incomplete", "msg": str(exc)}
                self._active_screen_id = None
                return

            # @OK or @ERR
            target = self._pending.get(req_id) if req_id else None
            if target is None and len(self._pending) == 1:
                target = next(iter(self._pending.values()))
            if target is not None:
                if kind == "ok":
                    if target.error is None:
                        target.result = msg["data"]
                else:
                    target.error = msg["data"] or {"code": "err", "msg": "command failed"}
                target.event.set()

    def command(self, cmd_str: str, timeout: float = 3.0) -> Dict[str, Any]:
        if not self.is_open:
            raise DeviceError("Serial port is not open", code="not_open")
        req_id = f"c{next(self._id_counter)}"
        req = _PendingRequest(req_id=req_id)
        with self._pending_lock:
            self._pending[req_id] = req
        try:
            self.send_raw(f"@{req_id} {cmd_str}")
            if not req.event.wait(timeout=timeout):
                raise DeviceError(f"Timeout waiting for reply to {cmd_str!r}", code="timeout")
            if req.error is not None:
                raise DeviceError(
                    str(req.error.get("msg", "command failed")),
                    code=str(req.error.get("code", "err")),
                )
            return req.result or {}
        finally:
            with self._pending_lock:
                self._pending.pop(req_id, None)

    def screenshot(
        self,
        timeout: float = 10.0,
        round_mask: bool = False,
    ) -> Tuple[bytes, Dict[str, Any]]:
        if not self.is_open:
            raise DeviceError("Serial port is not open", code="not_open")
        req_id = f"s{next(self._id_counter)}"
        req = _PendingRequest(req_id=req_id, is_screen=True)
        with self._pending_lock:
            self._pending[req_id] = req
        try:
            self.send_raw(f"@{req_id} screen")
            if not req.event.wait(timeout=timeout):
                raise DeviceError("Timeout waiting for screen capture", code="timeout")
            if req.error is not None:
                raise DeviceError(
                    str(req.error.get("msg", "screen capture failed")),
                    code=str(req.error.get("code", "capture_failed")),
                )
            if req.screen_raw is None:
                raise DeviceError("No screen frame received", code="capture_failed")
            png_bytes = rgb565le_to_png(req.screen_raw, 240, 240, round_mask=round_mask)
            meta = dict(req.result or {})
            if req.screen_meta:
                meta.update(req.screen_meta)
            return png_bytes, meta
        finally:
            with self._pending_lock:
                self._pending.pop(req_id, None)
                if self._active_screen_id == req_id:
                    self._active_screen_id = None


class ProxyClient:
    """HTTP client talking to a running `rw serve` / `rw ui` instance."""

    def __init__(self, base_url: str = "http://127.0.0.1:8765") -> None:
        self.base_url = base_url.rstrip("/")

    def is_alive(self) -> bool:
        try:
            with urllib.request.urlopen(self.base_url + "/api/health", timeout=0.6) as resp:
                return resp.status == 200
        except (urllib.error.URLError, TimeoutError, OSError):
            return False

    def command(self, cmd_str: str, timeout: float = 5.0) -> Dict[str, Any]:
        body = json.dumps({"cmd": cmd_str, "timeout": timeout}).encode("utf-8")
        req = urllib.request.Request(self.base_url + "/api/cmd", data=body, method="POST")
        req.add_header("Content-Type", "application/json")
        try:
            with urllib.request.urlopen(req, timeout=timeout + 1.0) as resp:
                payload = json.loads(resp.read().decode("utf-8"))
        except urllib.error.HTTPError as exc:
            err_body = exc.read().decode("utf-8", errors="replace")
            try:
                err_json = json.loads(err_body)
                raise DeviceError(err_json.get("error", err_body), code=err_json.get("code", "http_error"))
            except json.JSONDecodeError:
                raise DeviceError(err_body, code="http_error")
        if not payload.get("ok"):
            raise DeviceError(payload.get("error", "command failed"), code=payload.get("code", "err"))
        return payload.get("data", {})

    def screenshot(
        self,
        timeout: float = 12.0,
        round_mask: bool = False,
    ) -> Tuple[bytes, Dict[str, Any]]:
        url = f"{self.base_url}/api/screen.png?round={'1' if round_mask else '0'}"
        try:
            with urllib.request.urlopen(url, timeout=timeout) as resp:
                png = resp.read()
                meta_hdr = resp.headers.get("X-Screen-Meta", "{}")
                try:
                    meta = json.loads(meta_hdr)
                except Exception:
                    meta = {}
                return png, meta
        except urllib.error.HTTPError as exc:
            raise DeviceError(exc.read().decode("utf-8", errors="replace"), code="http_error")

    def close(self) -> None:
        pass
