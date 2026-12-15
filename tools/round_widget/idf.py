"""ESP-IDF discovery and build/flash/monitor runners."""

from __future__ import annotations

import glob
import json
import os
import shlex
import subprocess
import sys
import urllib.error
import urllib.request
from pathlib import Path
from typing import List, Optional, Tuple


def repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def find_idf_path(explicit: Optional[str] = None) -> Path:
    candidates: List[Path] = []
    if explicit:
        candidates.append(Path(explicit).expanduser())
    env_idf = os.environ.get("IDF_PATH", "").strip()
    if env_idf:
        candidates.append(Path(env_idf).expanduser())

    home = Path.home()
    for pattern in (
        str(home / "esp" / "esp-idf*"),
        str(home / "esp-idf*"),
    ):
        for match in sorted(glob.glob(pattern), reverse=True):
            candidates.append(Path(match))

    for path in candidates:
        if path.is_dir() and (
            (path / "export.ps1").is_file() or (path / "export.sh").is_file()
        ):
            return path

    raise RuntimeError(
        "ESP-IDF directory not found. Set IDF_PATH or install ESP-IDF under ~/esp/esp-idf-*."
    )


def _server_port_call(server_url: Optional[str], action: str) -> bool:
    if not server_url:
        return False
    url = server_url.rstrip("/") + f"/api/port/{action}"
    req = urllib.request.Request(url, data=b"{}", method="POST")
    req.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(req, timeout=2.0) as resp:
            return 200 <= resp.status < 300
    except (urllib.error.URLError, TimeoutError, OSError):
        return False


def _ps_quote(arg: str) -> str:
    return "'" + arg.replace("'", "''") + "'"


def run_idf(
    args: List[str],
    idf_path: Optional[str] = None,
    cwd: Optional[Path] = None,
    capture: bool = False,
) -> Tuple[int, str]:
    idf_dir = find_idf_path(idf_path)
    work_dir = str(cwd or repo_root())

    if sys.platform == "win32":
        export_ps1 = idf_dir / "export.ps1"
        if not export_ps1.is_file():
            raise RuntimeError(f"Missing export.ps1 in {idf_dir}")
        quoted_args = " ".join(_ps_quote(a) for a in args)
        ps_cmd = (
            f"& {_ps_quote(str(export_ps1))} | Out-Null; "
            f"idf.py {quoted_args}; "
            f"exit $LASTEXITCODE"
        )
        cmd = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", ps_cmd]
    else:
        export_sh = idf_dir / "export.sh"
        if not export_sh.is_file():
            raise RuntimeError(f"Missing export.sh in {idf_dir}")
        quoted_args = " ".join(shlex.quote(a) for a in args)
        sh_cmd = f". {shlex.quote(str(export_sh))} >/dev/null && idf.py {quoted_args}"
        cmd = ["bash", "-lc", sh_cmd]

    if capture:
        proc = subprocess.run(
            cmd,
            cwd=work_dir,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        return proc.returncode, proc.stdout

    proc = subprocess.run(cmd, cwd=work_dir)
    return proc.returncode, ""


def build(idf_path: Optional[str] = None, capture: bool = False) -> Tuple[int, str]:
    return run_idf(["build"], idf_path=idf_path, capture=capture)


def flash(
    port: str,
    idf_path: Optional[str] = None,
    server_url: Optional[str] = None,
    capture: bool = False,
) -> Tuple[int, str]:
    released = _server_port_call(server_url, "release")
    try:
        return run_idf(["-p", port, "flash"], idf_path=idf_path, capture=capture)
    finally:
        if released:
            _server_port_call(server_url, "acquire")


def monitor(
    port: str,
    idf_path: Optional[str] = None,
    server_url: Optional[str] = None,
) -> int:
    released = _server_port_call(server_url, "release")
    try:
        rc, _ = run_idf(["-p", port, "monitor"], idf_path=idf_path, capture=False)
        return rc
    finally:
        if released:
            _server_port_call(server_url, "acquire")


def build_flash_monitor(
    port: str,
    idf_path: Optional[str] = None,
    server_url: Optional[str] = None,
    do_monitor: bool = True,
) -> int:
    rc, _ = build(idf_path=idf_path, capture=False)
    if rc != 0:
        return rc
    released = _server_port_call(server_url, "release")
    try:
        args = ["-p", port, "flash"] + (["monitor"] if do_monitor else [])
        rc, _ = run_idf(args, idf_path=idf_path, capture=False)
        return rc
    finally:
        if released:
            _server_port_call(server_url, "acquire")
