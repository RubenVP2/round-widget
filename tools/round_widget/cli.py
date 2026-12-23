"""Command-line interface for round-widget."""

from __future__ import annotations

import argparse
import datetime as dt
import getpass
import json
import signal
import sys
import urllib.error
import urllib.request
import webbrowser
from pathlib import Path
from typing import Any, Dict, List, Optional

from . import demo as demo_mod
from . import idf as idf_mod
from . import ports as ports_mod
from . import spotify_auth as spotify_auth_mod
from .device import DeviceClient, DeviceError, ProxyClient
from .server import LocalServer


def _quote_arg(val: str) -> str:
    escaped = val.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def _print_result(obj: Any, as_json: bool) -> None:
    if as_json:
        print(json.dumps(obj, ensure_ascii=False))
    elif isinstance(obj, dict):
        for k, v in obj.items():
            print(f"{k}: {v}")
    else:
        print(obj)


def _open_client(port: Optional[str], server_url: str) -> Any:
    proxy = ProxyClient(server_url)
    if proxy.is_alive():
        return proxy
    resolved = ports_mod.detect_port(port)
    return DeviceClient(resolved)


def _add_common_flags(parser: argparse.ArgumentParser, suppress_defaults: bool) -> None:
    default = argparse.SUPPRESS if suppress_defaults else None
    parser.add_argument("--port", "-p", default=default, help="Serial port (auto-detected if omitted)")
    parser.add_argument(
        "--json",
        action="store_true",
        default=argparse.SUPPRESS if suppress_defaults else False,
        help="Emit machine-readable JSON output",
    )
    parser.add_argument(
        "--server",
        default=argparse.SUPPRESS if suppress_defaults else "http://127.0.0.1:8765",
        help="Local rw serve/ui URL (default: http://127.0.0.1:8765)",
    )
    parser.add_argument("--idf-path", default=default, help="Path to ESP-IDF directory")


def build_parser() -> argparse.ArgumentParser:
    common = argparse.ArgumentParser(add_help=False)
    _add_common_flags(common, suppress_defaults=True)

    root = argparse.ArgumentParser(
        prog="rw",
        description="Local CLI & web dashboard controller for round-widget (ESP32-C3).",
    )
    _add_common_flags(root, suppress_defaults=False)
    sub = root.add_subparsers(dest="command", required=True)

    sub.add_parser("ports", parents=[common], help="List detected serial ports")
    sub.add_parser("build", parents=[common], help="Compile firmware with idf.py build")
    sub.add_parser("flash", parents=[common], help="Flash firmware to auto-detected ESP32-C3")
    sub.add_parser("monitor", parents=[common], help="Open idf.py serial monitor")

    p_dev = sub.add_parser("dev", parents=[common], help="Build, flash, and monitor in one command")
    p_dev.add_argument("--no-monitor", action="store_true", help="Stop after flashing")

    sub.add_parser("status", parents=[common], help="Get live device status")

    # world
    p_world = sub.add_parser("world", parents=[common], help="Set time, weather, or network state")
    sub_world = p_world.add_subparsers(dest="world_cmd", required=True)
    p_wt = sub_world.add_parser("time", parents=[common], help="Set time (HH:MM[:SS] or 'now')")
    p_wt.add_argument("value")
    p_ww = sub_world.add_parser("weather", parents=[common], help="Set weather")
    p_ww.add_argument("value", choices=["clear", "rain", "cold", "hot", "storm"])
    p_wn = sub_world.add_parser("net", parents=[common], help="Set network state")
    p_wn.add_argument("value", choices=["none", "up", "down"])

    # scene
    p_scene = sub.add_parser("scene", parents=[common], help="Trigger a companion scene")
    p_scene.add_argument("name", choices=["sneeze", "yawn", "clock", "sleep", "wink"])

    # face
    p_face = sub.add_parser("face", parents=[common], help="Switch or query face")
    p_face.add_argument("target", nargs="?", default="next", help="next, prev, face name, or 0..7")

    # wifi
    p_wifi = sub.add_parser("wifi", parents=[common], help="Configure Wi-Fi STA credentials on the device")
    sub_wifi = p_wifi.add_subparsers(dest="wifi_cmd", required=True)
    sub_wifi.add_parser("status", parents=[common], help="Show Wi-Fi connection status")
    p_wset = sub_wifi.add_parser("set", parents=[common], help="Save SSID and password to NVS and connect")
    p_wset.add_argument("ssid")
    p_wset.add_argument("password", nargs="?", help="Wi-Fi password (prompted if omitted unless --open)")
    p_wset.add_argument("--open", action="store_true", help="Connect to an open network without password")
    sub_wifi.add_parser("clear", parents=[common], help="Clear stored Wi-Fi credentials")

    # spotify
    p_spot = sub.add_parser("spotify", parents=[common], help="Provision and monitor direct Spotify Web API sync")
    sub_spot = p_spot.add_subparsers(dest="spotify_cmd", required=True)
    p_slog = sub_spot.add_parser("login", parents=[common], help="Authenticate via OAuth2 PKCE and push to device")
    p_slog.add_argument("--client-id", required=True, help="Spotify App Client ID")
    p_slog.add_argument("--callback-port", type=int, default=8888, help="Local 127.0.0.1 callback port (default 8888)")
    p_slog.add_argument("--no-open", action="store_true", help="Do not automatically open the browser")
    sub_spot.add_parser("status", parents=[common], help="Show Spotify sync status")
    sub_spot.add_parser("poll", parents=[common], help="Trigger an immediate Spotify poll")
    sub_spot.add_parser("clear", parents=[common], help="Clear stored Spotify credentials")

    # music
    p_mus = sub.add_parser("music", parents=[common], help="Inspect or simulate Now Playing music state")
    sub_mus = p_mus.add_subparsers(dest="music_cmd", required=True)
    sub_mus.add_parser("status", parents=[common], help="Get current music/podcast playback state")
    p_mplay = sub_mus.add_parser("play", parents=[common], help="Simulate playing track or podcast")
    p_mplay.add_argument("kind", choices=["track", "podcast"])
    p_mplay.add_argument("title")
    p_mplay.add_argument("artist")
    p_mplay.add_argument("--duration", type=int, default=180, help="Duration in seconds (default 180)")
    p_mplay.add_argument("--progress", type=int, default=0, help="Progress in seconds (default 0)")
    p_mplay.add_argument("--color", help="Override accent colour (#RRGGBB)")
    sub_mus.add_parser("pause", parents=[common], help="Simulate paused playback")
    sub_mus.add_parser("off", parents=[common], help="Clear manual music override and resume Spotify polling")

    # btn
    p_btn = sub.add_parser("btn", parents=[common], help="Simulate button actions")
    p_btn.add_argument("action", choices=["click", "double", "hold", "hold_start", "hold_end", "long"])
    p_btn.add_argument("ms", nargs="?", type=int, help="Hold duration in ms (for 'hold')")

    # audio
    p_aud = sub.add_parser("audio", parents=[common], help="Audio snapshot, stream, and NVS thresholds")
    sub_aud = p_aud.add_subparsers(dest="audio_cmd", required=True)
    sub_aud.add_parser("snap", parents=[common], help="Read one live audio snapshot (24 bands)")
    p_astream = sub_aud.add_parser("stream", parents=[common], help="Toggle live @AUD stream")
    p_astream.add_argument("mode", nargs="?", choices=["on", "off"])
    p_astream.add_argument("hz", nargs="?", type=int)

    p_acfg = sub_aud.add_parser("cfg", parents=[common], help="Get/set/save/reset detection thresholds")
    sub_acfg = p_acfg.add_subparsers(dest="cfg_cmd", required=True)
    sub_acfg.add_parser("get", parents=[common], help="Read current thresholds")
    p_acfg_set = sub_acfg.add_parser("set", parents=[common], help="Set threshold key/value pairs")
    p_acfg_set.add_argument("pairs", nargs="+", help="key1 val1 [key2 val2 ...]")
    p_acfg_set.add_argument("--save", action="store_true", help="Also save to NVS flash")
    sub_acfg.add_parser("save", parents=[common], help="Persist current thresholds to NVS flash")
    sub_acfg.add_parser("reset", parents=[common], help="Erase NVS overrides and restore defaults")

    # screenshot
    p_scr = sub.add_parser("screenshot", parents=[common], help="Capture LVGL screen over serial to PNG")
    p_scr.add_argument("-o", "--out", default="screenshot.png", help="Output PNG path")
    p_scr.add_argument("--round", action="store_true", help="Apply 240px circular alpha mask")

    # led
    p_led = sub.add_parser("led", parents=[common], help="Control the 2 WS2812B LEDs")
    p_led.add_argument("args", nargs="*", help="auto | off | #RRGGBB | r g b")

    # sfx
    p_sfx = sub.add_parser("sfx", parents=[common], help="Play test sounds on speaker")
    p_sfx.add_argument("kind", choices=["chirp", "vibrato", "noise", "purr", "beep", "chime"])
    p_sfx.add_argument("args", nargs="*", help="Optional frequency/duration args")

    # demo
    p_demo = sub.add_parser("demo", parents=[common], help="Run scripted demos")
    sub_demo = p_demo.add_subparsers(dest="demo_cmd", required=True)
    p_drun = sub_demo.add_parser("run", parents=[common], help="Run a .demo or .json demo")
    p_drun.add_argument("file", help="Path to .demo or .json file")
    p_drun.add_argument("--out", help="Write full JSONL timeline/logs here")
    p_drun.add_argument("--screenshots-dir", help="Directory for demo screenshots")

    # raw cmd
    p_cmd = sub.add_parser("cmd", parents=[common], help="Send a raw console command")
    p_cmd.add_argument("raw", nargs="+", help="Raw command tokens")

    # ui / serve / stop
    p_ui = sub.add_parser("ui", parents=[common], help="Start local web UI server and open browser")
    p_ui.add_argument("--http-port", type=int, default=8765, help="Localhost HTTP port (default 8765)")
    p_ui.add_argument("--no-open", action="store_true", help="Do not open default web browser")

    p_srv = sub.add_parser("serve", parents=[common], help="Start headless local HTTP/SSE port-sharing server")
    p_srv.add_argument("--http-port", type=int, default=8765, help="Localhost HTTP port (default 8765)")

    p_stop = sub.add_parser("stop", parents=[common], help="Stop a running local rw serve/ui server")
    p_stop.add_argument("--http-port", type=int, default=8765, help="Localhost HTTP port (default 8765)")

    return root


def _serve(port: Optional[str], http_port: int, open_browser: bool, as_json: bool) -> int:
    serial_port = ports_mod.detect_port(port)
    client = DeviceClient(serial_port)
    server = LocalServer(client, host="127.0.0.1", port=http_port)

    def _sig_handler(_signum: int, _frame: Any) -> None:
        server.stop()

    signal.signal(signal.SIGINT, _sig_handler)
    if hasattr(signal, "SIGTERM"):
        signal.signal(signal.SIGTERM, _sig_handler)

    if as_json:
        print(json.dumps({"ok": True, "url": server.url, "serial_port": serial_port}), flush=True)
    else:
        print(f"round-widget local server listening on {server.url} (serial: {serial_port}). Ctrl+C to stop.")

    if open_browser:
        webbrowser.open(server.url)

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.stop()
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    as_json: bool = bool(getattr(args, "json", False))
    server_url: str = getattr(args, "server", "http://127.0.0.1:8765")
    port_arg: Optional[str] = getattr(args, "port", None)
    idf_path: Optional[str] = getattr(args, "idf_path", None)

    try:
        cmd = args.command
        if cmd == "ports":
            ports = [p.to_dict() for p in ports_mod.list_ports()]
            detected = None
            try:
                detected = ports_mod.detect_port(port_arg)
            except RuntimeError:
                pass
            if as_json:
                _print_result({"detected": detected, "ports": ports}, True)
            else:
                print(f"Detected: {detected or 'none'}")
                for p in ports:
                    tag = " [ESP32-C3]" if p["is_esp32c3_jtag"] else (" [Espressif]" if p["is_espressif"] else "")
                    print(f"  {p['device']}{tag} - {p['description']}")
            return 0

        if cmd == "build":
            rc, out = idf_mod.build(idf_path=idf_path, capture=as_json)
            if as_json:
                _print_result({"ok": rc == 0, "returncode": rc, "output_tail": out[-2000:]}, True)
            return rc

        if cmd == "flash":
            port = ports_mod.detect_port(port_arg)
            rc, out = idf_mod.flash(port=port, idf_path=idf_path, server_url=server_url, capture=as_json)
            if as_json:
                _print_result({"ok": rc == 0, "port": port, "returncode": rc, "output_tail": out[-2000:]}, True)
            return rc

        if cmd == "monitor":
            port = ports_mod.detect_port(port_arg)
            return idf_mod.monitor(port=port, idf_path=idf_path, server_url=server_url)

        if cmd == "dev":
            port = ports_mod.detect_port(port_arg)
            return idf_mod.build_flash_monitor(
                port=port,
                idf_path=idf_path,
                server_url=server_url,
                do_monitor=not args.no_monitor,
            )

        if cmd == "ui":
            return _serve(port_arg, args.http_port, open_browser=not args.no_open, as_json=as_json)

        if cmd == "serve":
            return _serve(port_arg, args.http_port, open_browser=False, as_json=as_json)

        if cmd == "stop":
            url = f"http://127.0.0.1:{args.http_port}/api/shutdown"
            req = urllib.request.Request(url, data=b"{}", method="POST")
            with urllib.request.urlopen(req, timeout=2.0) as resp:
                data = json.loads(resp.read().decode("utf-8"))
            _print_result(data, as_json)
            return 0

        # Commands talking to the device
        client = _open_client(port_arg, server_url)
        try:
            if cmd == "status":
                _print_result(client.command("status"), as_json)
                return 0

            if cmd == "world":
                if args.world_cmd == "time":
                    val = args.value
                    if val == "now":
                        val = dt.datetime.now().strftime("%H:%M:%S")
                    res = client.command(f"time {val}")
                elif args.world_cmd == "weather":
                    res = client.command(f"weather {args.value}")
                else:
                    res = client.command(f"net {args.value}")
                _print_result(res, as_json)
                return 0

            if cmd == "scene":
                _print_result(client.command(f"scene {args.name}"), as_json)
                return 0

            if cmd == "face":
                _print_result(client.command(f"face {args.target}"), as_json)
                return 0

            if cmd == "wifi":
                if args.wifi_cmd == "status":
                    _print_result(client.command("wifi status"), as_json)
                elif args.wifi_cmd == "clear":
                    _print_result(client.command("wifi clear"), as_json)
                elif args.wifi_cmd == "set":
                    pw = "" if args.open else args.password
                    if pw is None:
                        pw = getpass.getpass(f"Password for {args.ssid!r} (leave blank for open): ")
                    res = client.command(f"wifi set {_quote_arg(args.ssid)} {_quote_arg(pw)}")
                    _print_result(res, as_json)
                return 0

            if cmd == "spotify":
                if args.spotify_cmd == "status":
                    _print_result(client.command("spotify status"), as_json)
                elif args.spotify_cmd == "poll":
                    _print_result(client.command("spotify poll"), as_json)
                elif args.spotify_cmd == "clear":
                    _print_result(client.command("spotify clear"), as_json)
                elif args.spotify_cmd == "login":
                    auth = spotify_auth_mod.run_pkce_login(
                        client_id=args.client_id,
                        callback_port=args.callback_port,
                        open_browser=not args.no_open,
                        log_fn=lambda msg: print(msg, file=sys.stderr),
                    )
                    res = client.command(
                        f"spotify auth {_quote_arg(auth['client_id'])} {_quote_arg(auth['refresh_token'])}",
                        timeout=5.0,
                    )
                    res_safe = {**res, "refresh_token": "***"}
                    _print_result(res_safe, as_json)
                return 0

            if cmd == "music":
                if args.music_cmd == "status":
                    _print_result(client.command("music status"), as_json)
                elif args.music_cmd == "pause":
                    _print_result(client.command("music pause"), as_json)
                elif args.music_cmd == "off":
                    _print_result(client.command("music off"), as_json)
                elif args.music_cmd == "play":
                    parts = [
                        "music",
                        "play",
                        args.kind,
                        _quote_arg(args.title),
                        _quote_arg(args.artist),
                        str(args.duration),
                        str(args.progress),
                    ]
                    if args.color:
                        parts.append(args.color)
                    _print_result(client.command(" ".join(parts)), as_json)
                return 0

            if cmd == "btn":
                line = f"btn {args.action}" + (f" {args.ms}" if args.ms is not None else "")
                timeout = (args.ms / 1000.0 + 3.0) if (args.action == "hold" and args.ms) else 4.0
                _print_result(client.command(line, timeout=timeout), as_json)
                return 0

            if cmd == "audio":
                if args.audio_cmd == "snap":
                    _print_result(client.command("audio snap"), as_json)
                    return 0
                if args.audio_cmd == "stream":
                    if not args.mode:
                        res = client.command("audio stream")
                    elif args.mode == "off":
                        res = client.command("audio stream off")
                    else:
                        hz = f" {args.hz}" if args.hz is not None else ""
                        res = client.command(f"audio stream on{hz}")
                    _print_result(res, as_json)
                    return 0
                if args.audio_cmd == "cfg":
                    if args.cfg_cmd == "get":
                        _print_result(client.command("audio cfg get"), as_json)
                    elif args.cfg_cmd == "save":
                        _print_result(client.command("audio cfg save"), as_json)
                    elif args.cfg_cmd == "reset":
                        _print_result(client.command("audio cfg reset"), as_json)
                    elif args.cfg_cmd == "set":
                        if len(args.pairs) % 2 != 0:
                            raise ValueError("audio cfg set requires key value pairs")
                        res = client.command("audio cfg set " + " ".join(args.pairs))
                        if args.save:
                            client.command("audio cfg save")
                            res = {"saved": True, "cfg": res}
                        _print_result(res, as_json)
                    return 0

            if cmd == "screenshot":
                png, meta = client.screenshot(round_mask=args.round)
                out_path = Path(args.out)
                out_path.parent.mkdir(parents=True, exist_ok=True)
                out_path.write_bytes(png)
                payload = {"path": str(out_path.resolve()), "bytes": len(png), **meta}
                _print_result(payload, as_json)
                return 0

            if cmd == "led":
                line = "led" + (" " + " ".join(args.args) if args.args else "")
                _print_result(client.command(line), as_json)
                return 0

            if cmd == "sfx":
                line = f"sfx {args.kind}" + (" " + " ".join(args.args) if args.args else "")
                timeout = 7.0 if args.kind == "purr" else 3.0
                _print_result(client.command(line, timeout=timeout), as_json)
                return 0

            if cmd == "demo":
                if args.demo_cmd == "run":
                    res = demo_mod.run_demo(
                        client,
                        Path(args.file),
                        out_jsonl=Path(args.out) if args.out else None,
                        screenshots_dir=Path(args.screenshots_dir) if args.screenshots_dir else None,
                    )
                    summary = {k: v for k, v in res.items() if k != "records"} if as_json else res
                    _print_result(summary, as_json)
                    return 1 if res["errors"] else 0

            if cmd == "cmd":
                _print_result(client.command(" ".join(args.raw)), as_json)
                return 0

        finally:
            client.close()

    except DeviceError as exc:
        if as_json:
            print(json.dumps({"ok": False, "code": exc.code, "error": str(exc)}), file=sys.stderr)
        else:
            print(f"Error [{exc.code}]: {exc}", file=sys.stderr)
        return 1
    except urllib.error.URLError as exc:
        if as_json:
            print(json.dumps({"ok": False, "code": "connection_error", "error": str(exc)}), file=sys.stderr)
        else:
            print(f"Connection error: {exc}", file=sys.stderr)
        return 1
    except Exception as exc:
        if as_json:
            print(json.dumps({"ok": False, "code": "error", "error": str(exc)}), file=sys.stderr)
        else:
            print(f"Error: {exc}", file=sys.stderr)
        return 1

    return 0
