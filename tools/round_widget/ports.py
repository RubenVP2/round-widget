"""Serial port discovery for ESP32-C3 USB Serial/JTAG."""

from __future__ import annotations

import os
from dataclasses import asdict, dataclass
from typing import List, Optional

ESPRESSIF_VID = 0x303A
ESP32C3_USB_JTAG_PID = 0x1001


@dataclass
class PortInfo:
    device: str
    description: str
    hwid: str
    vid: Optional[int]
    pid: Optional[int]
    manufacturer: Optional[str]
    product: Optional[str]
    is_espressif: bool
    is_esp32c3_jtag: bool

    def to_dict(self) -> dict:
        return asdict(self)


def list_ports() -> List[PortInfo]:
    from serial.tools import list_ports as serial_list_ports

    out: List[PortInfo] = []
    for p in sorted(serial_list_ports.comports(), key=lambda x: x.device):
        vid = getattr(p, "vid", None)
        pid = getattr(p, "pid", None)
        is_esp = vid == ESPRESSIF_VID
        is_jtag = is_esp and pid == ESP32C3_USB_JTAG_PID
        out.append(
            PortInfo(
                device=p.device,
                description=p.description or "",
                hwid=p.hwid or "",
                vid=vid,
                pid=pid,
                manufacturer=getattr(p, "manufacturer", None),
                product=getattr(p, "product", None),
                is_espressif=is_esp,
                is_esp32c3_jtag=is_jtag,
            )
        )
    return out


def detect_port(explicit_port: Optional[str] = None) -> str:
    if explicit_port:
        return explicit_port
    env_port = os.environ.get("RW_PORT", "").strip()
    if env_port:
        return env_port

    ports = list_ports()
    for p in ports:
        if p.is_esp32c3_jtag:
            return p.device
    for p in ports:
        if p.is_espressif:
            return p.device
    for p in ports:
        desc = (p.description + " " + p.hwid).lower()
        if "usb" in desc or "jtag" in desc or "uart" in desc or "cp210" in desc or "ch340" in desc:
            return p.device

    raise RuntimeError(
        "No ESP32-C3 serial port detected. Connect the board over USB or pass --port <PORT>."
    )
