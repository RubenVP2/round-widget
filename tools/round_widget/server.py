"""Local-only HTTP + SSE server sharing the serial port between CLI and web UI."""

from __future__ import annotations

import json
import queue
import threading
import urllib.parse
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any, Dict, Optional

from .device import DeviceClient, DeviceError

_WEB_DIR = Path(__file__).resolve().parent / "web"


class _State:
    def __init__(self, client: DeviceClient) -> None:
        self.client = client
        self.lock = threading.Lock()
        self.port_released = False
        self.latest_png: Optional[bytes] = None
        self.latest_round_png: Optional[bytes] = None
        self.latest_meta: Dict[str, Any] = {}
        self.server: Optional[ThreadingHTTPServer] = None
        self.shutdown_event = threading.Event()


def _make_handler(state: _State):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, format: str, *args: Any) -> None:  # noqa: A002
            return

        def _send_bytes(
            self,
            status: int,
            body: bytes,
            content_type: str,
            extra_headers: Optional[Dict[str, str]] = None,
        ) -> None:
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            if extra_headers:
                for k, v in extra_headers.items():
                    self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

        def _send_json(self, status: int, obj: Dict[str, Any]) -> None:
            raw = json.dumps(obj, ensure_ascii=False).encode("utf-8")
            self._send_bytes(status, raw, "application/json; charset=utf-8")

        def _read_json_body(self) -> Dict[str, Any]:
            length = int(self.headers.get("Content-Length", "0") or "0")
            if length <= 0:
                return {}
            raw = self.rfile.read(length)
            return json.loads(raw.decode("utf-8"))

        def do_GET(self) -> None:  # noqa: N802
            parsed = urllib.parse.urlparse(self.path)
            path = parsed.path
            qs = urllib.parse.parse_qs(parsed.query)

            if path in ("/", "/index.html"):
                html_path = _WEB_DIR / "index.html"
                self._send_bytes(200, html_path.read_bytes(), "text/html; charset=utf-8")
                return

            if path == "/api/health":
                self._send_json(
                    200,
                    {
                        "ok": True,
                        "port": state.client.port,
                        "connected": state.client.is_open,
                        "released": state.port_released,
                    },
                )
                return

            if path == "/api/status":
                try:
                    data = state.client.command("status")
                    self._send_json(200, {"ok": True, "data": data})
                except DeviceError as exc:
                    self._send_json(503 if exc.code == "not_open" else 400, {"ok": False, "code": exc.code, "error": str(exc)})
                return

            if path == "/api/audio/cfg":
                try:
                    data = state.client.command("audio cfg get")
                    self._send_json(200, {"ok": True, "data": data})
                except DeviceError as exc:
                    self._send_json(503 if exc.code == "not_open" else 400, {"ok": False, "code": exc.code, "error": str(exc)})
                return

            if path == "/api/screen.png":
                round_mask = qs.get("round", ["0"])[0] in ("1", "true", "yes")
                try:
                    png, meta = state.client.screenshot(round_mask=round_mask)
                    with state.lock:
                        if round_mask:
                            state.latest_round_png = png
                        else:
                            state.latest_png = png
                        state.latest_meta = meta
                    self._send_bytes(
                        200,
                        png,
                        "image/png",
                        {"X-Screen-Meta": json.dumps(meta, ensure_ascii=False)},
                    )
                except DeviceError as exc:
                    self._send_json(503 if exc.code == "not_open" else 500, {"ok": False, "code": exc.code, "error": str(exc)})
                return

            if path == "/api/screen/latest.png":
                round_mask = qs.get("round", ["0"])[0] in ("1", "true", "yes")
                with state.lock:
                    cached = state.latest_round_png if round_mask else state.latest_png
                    meta = dict(state.latest_meta)
                if cached is not None:
                    self._send_bytes(
                        200,
                        cached,
                        "image/png",
                        {"X-Screen-Meta": json.dumps(meta, ensure_ascii=False)},
                    )
                    return
                try:
                    png, meta = state.client.screenshot(round_mask=round_mask)
                    with state.lock:
                        if round_mask:
                            state.latest_round_png = png
                        else:
                            state.latest_png = png
                        state.latest_meta = meta
                    self._send_bytes(200, png, "image/png", {"X-Screen-Meta": json.dumps(meta, ensure_ascii=False)})
                except DeviceError as exc:
                    self._send_json(503, {"ok": False, "code": exc.code, "error": str(exc)})
                return

            if path == "/api/events":
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "text/event-stream")
                self.send_header("Cache-Control", "no-cache")
                self.send_header("Connection", "keep-alive")
                self.end_headers()
                sub = state.client.subscribe(maxsize=256)
                try:
                    while not state.shutdown_event.is_set():
                        try:
                            msg = sub.get(timeout=0.8)
                        except queue.Empty:
                            self.wfile.write(b": ping\n\n")
                            self.wfile.flush()
                            continue
                        kind = msg.get("kind", "log")
                        payload = json.dumps(msg, ensure_ascii=False)
                        chunk = f"event: {kind}\ndata: {payload}\n\n".encode("utf-8")
                        self.wfile.write(chunk)
                        self.wfile.flush()
                except (BrokenPipeError, ConnectionResetError, OSError):
                    pass
                finally:
                    state.client.unsubscribe(sub)
                return

            self._send_json(404, {"ok": False, "error": "not found"})

        def do_POST(self) -> None:  # noqa: N802
            parsed = urllib.parse.urlparse(self.path)
            path = parsed.path

            if path == "/api/cmd":
                try:
                    body = self._read_json_body()
                    cmd = str(body.get("cmd", "")).strip()
                    timeout = float(body.get("timeout", 3.0))
                    if not cmd:
                        self._send_json(400, {"ok": False, "code": "bad_arg", "error": "empty cmd"})
                        return
                    data = state.client.command(cmd, timeout=timeout)
                    self._send_json(200, {"ok": True, "data": data})
                except DeviceError as exc:
                    self._send_json(400 if exc.code != "not_open" else 503, {"ok": False, "code": exc.code, "error": str(exc)})
                except Exception as exc:
                    self._send_json(400, {"ok": False, "code": "bad_request", "error": str(exc)})
                return

            if path == "/api/audio/cfg":
                try:
                    body = self._read_json_body()
                    action = str(body.get("action", "set"))
                    if action == "save":
                        data = state.client.command("audio cfg save")
                    elif action == "reset":
                        data = state.client.command("audio cfg reset")
                    elif action == "set":
                        values = body.get("values", {})
                        if not isinstance(values, dict) or not values:
                            self._send_json(400, {"ok": False, "code": "bad_arg", "error": "values dict required"})
                            return
                        pairs = " ".join(f"{k} {int(v)}" for k, v in values.items())
                        data = state.client.command(f"audio cfg set {pairs}")
                    else:
                        self._send_json(400, {"ok": False, "code": "bad_arg", "error": f"unknown action {action}"})
                        return
                    self._send_json(200, {"ok": True, "data": data})
                except DeviceError as exc:
                    self._send_json(400 if exc.code != "not_open" else 503, {"ok": False, "code": exc.code, "error": str(exc)})
                except Exception as exc:
                    self._send_json(400, {"ok": False, "code": "bad_request", "error": str(exc)})
                return

            if path == "/api/port/release":
                with state.lock:
                    state.port_released = True
                    state.client.close()
                self._send_json(200, {"ok": True, "released": True})
                return

            if path == "/api/port/acquire":
                with state.lock:
                    state.port_released = False
                    try:
                        state.client.open()
                        self._send_json(200, {"ok": True, "connected": state.client.is_open})
                    except Exception as exc:
                        self._send_json(503, {"ok": False, "error": str(exc)})
                return

            if path == "/api/shutdown":
                self._send_json(200, {"ok": True, "shutting_down": True})
                state.shutdown_event.set()
                if state.server is not None:
                    threading.Thread(target=state.server.shutdown, daemon=True).start()
                return

            self._send_json(404, {"ok": False, "error": "not found"})

    return Handler


class LocalServer:
    """Localhost HTTP + SSE server bound strictly to 127.0.0.1."""

    def __init__(self, client: DeviceClient, host: str = "127.0.0.1", port: int = 8765) -> None:
        if host not in ("127.0.0.1", "localhost"):
            raise ValueError("LocalServer must bind only to 127.0.0.1 / localhost")
        self.state = _State(client)
        self.httpd = ThreadingHTTPServer((host, port), _make_handler(self.state))
        self.httpd.daemon_threads = True
        self.state.server = self.httpd
        self.host = host
        self.port = self.httpd.server_address[1]
        self._thread: Optional[threading.Thread] = None

    @property
    def url(self) -> str:
        return f"http://{self.host}:{self.port}"

    def serve_forever(self) -> None:
        try:
            self.httpd.serve_forever(poll_interval=0.2)
        finally:
            self.state.shutdown_event.set()
            self.httpd.server_close()

    def start_in_thread(self) -> threading.Thread:
        self._thread = threading.Thread(target=self.serve_forever, name="rw-http", daemon=True)
        self._thread.start()
        return self._thread

    def stop(self) -> None:
        self.state.shutdown_event.set()
        self.httpd.shutdown()
        if self._thread is not None:
            self._thread.join(timeout=2.0)
        self.state.client.close()
