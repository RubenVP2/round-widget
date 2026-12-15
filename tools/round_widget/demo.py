"""Declarative demo runner (.demo text or .json) with timeline & log capture."""

from __future__ import annotations

import json
import queue
import re
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable, Dict, List, Optional

from .device import DeviceClient

_TIME_RE = re.compile(r"^(\d+(?:\.\d+)?)\s*(ms|s)?$", re.IGNORECASE)


@dataclass
class DemoStep:
    at_s: float
    action: str  # "cmd" or "screenshot"
    value: str
    round_mask: bool = False


def _parse_time_s(token: str) -> float:
    m = _TIME_RE.match(token.strip())
    if not m:
        raise ValueError(f"Invalid timestamp {token!r}; expected e.g. '1.5s' or '500ms'")
    val = float(m.group(1))
    unit = (m.group(2) or "s").lower()
    return val / 1000.0 if unit == "ms" else val


def load_demo(path: Path) -> tuple[str, List[DemoStep]]:
    text = path.read_text(encoding="utf-8")
    if path.suffix.lower() == ".json":
        doc = json.loads(text)
        name = str(doc.get("name") or path.stem)
        steps: List[DemoStep] = []
        for idx, item in enumerate(doc.get("steps", [])):
            at_raw = item.get("at", 0)
            at_s = _parse_time_s(at_raw) if isinstance(at_raw, str) else float(at_raw)
            if "screenshot" in item:
                steps.append(
                    DemoStep(
                        at_s=at_s,
                        action="screenshot",
                        value=str(item["screenshot"]),
                        round_mask=bool(item.get("round", False)),
                    )
                )
            elif "cmd" in item:
                steps.append(DemoStep(at_s=at_s, action="cmd", value=str(item["cmd"])))
            else:
                raise ValueError(f"Step {idx} must have 'cmd' or 'screenshot'")
        steps.sort(key=lambda s: s.at_s)
        return name, steps

    steps = []
    for lineno, raw_line in enumerate(text.splitlines(), start=1):
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(None, 1)
        if len(parts) < 2:
            raise ValueError(f"{path}:{lineno}: expected '<time> <command>'")
        at_s = _parse_time_s(parts[0])
        rest = parts[1].strip()
        if rest.startswith("screenshot"):
            sc_parts = rest.split()
            out_name = sc_parts[1] if len(sc_parts) > 1 else f"shot_{len(steps) + 1}.png"
            round_mask = "--round" in sc_parts[2:]
            steps.append(DemoStep(at_s=at_s, action="screenshot", value=out_name, round_mask=round_mask))
        else:
            steps.append(DemoStep(at_s=at_s, action="cmd", value=rest))
    steps.sort(key=lambda s: s.at_s)
    return path.stem, steps


def run_demo(
    client: Any,
    demo_path: Path,
    out_jsonl: Optional[Path] = None,
    screenshots_dir: Optional[Path] = None,
    sleep_fn: Callable[[float], None] = time.sleep,
    clock_fn: Callable[[], float] = time.monotonic,
) -> Dict[str, Any]:
    name, steps = load_demo(demo_path)
    sub_q: Optional[queue.Queue] = client.subscribe() if isinstance(client, DeviceClient) else None
    records: List[Dict[str, Any]] = []
    saved_screenshots: List[str] = []
    errors: List[Dict[str, Any]] = []

    shot_root = screenshots_dir or (out_jsonl.parent if out_jsonl else Path.cwd())
    t0 = clock_fn()

    def drain_stream() -> None:
        if sub_q is None:
            return
        while True:
            try:
                msg = sub_q.get_nowait()
            except queue.Empty:
                break
            records.append({"t_s": round(clock_fn() - t0, 3), "stream": msg})

    try:
        for step in steps:
            delay = step.at_s - (clock_fn() - t0)
            if delay > 0:
                sleep_fn(delay)
            drain_stream()
            step_t = round(clock_fn() - t0, 3)

            if step.action == "screenshot":
                try:
                    png, meta = client.screenshot(round_mask=step.round_mask)
                    target = Path(step.value)
                    if not target.is_absolute():
                        target = shot_root / target
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(png)
                    saved_screenshots.append(str(target))
                    records.append(
                        {
                            "t_s": step_t,
                            "action": "screenshot",
                            "path": str(target),
                            "bytes": len(png),
                            "meta": meta,
                        }
                    )
                except Exception as exc:
                    err = {"t_s": step_t, "action": "screenshot", "target": step.value, "error": str(exc)}
                    errors.append(err)
                    records.append(err)
            else:
                try:
                    res = client.command(step.value)
                    records.append({"t_s": step_t, "action": "cmd", "cmd": step.value, "ok": True, "data": res})
                except Exception as exc:
                    err = {"t_s": step_t, "action": "cmd", "cmd": step.value, "ok": False, "error": str(exc)}
                    errors.append(err)
                    records.append(err)

        drain_stream()
    finally:
        if sub_q is not None and isinstance(client, DeviceClient):
            client.unsubscribe(sub_q)

    if out_jsonl is not None:
        out_jsonl.parent.mkdir(parents=True, exist_ok=True)
        with out_jsonl.open("w", encoding="utf-8") as fh:
            for rec in records:
                fh.write(json.dumps(rec, ensure_ascii=False) + "\n")

    return {
        "demo": name,
        "steps": len(steps),
        "duration_s": round(clock_fn() - t0, 3),
        "screenshots": saved_screenshots,
        "errors": errors,
        "log_records": len(records),
        "out_jsonl": str(out_jsonl) if out_jsonl else None,
        "records": records,
    }
