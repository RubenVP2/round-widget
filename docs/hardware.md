# Hardware: ESP32-C3 round-screen AI toy board (1.28")

Sold on AliExpress as an "AI voice" toy board, shipped with the XiaoZhi firmware
(board id `toy-ai-core-c3-1.28`). This board is not in the public XiaoZhi repository;
the pin map below was recovered from the factory firmware.

## Chip

| Item     | Value                                        |
|----------|----------------------------------------------|
| SoC      | ESP32-C3 (QFN32) rev v0.4, RISC-V, 160 MHz   |
| Flash    | 16 MB (DIO)                                  |
| PSRAM    | none (~400 KB SRAM total)                    |
| Wi-Fi    | 2.4 GHz only, BLE 5                          |
| USB      | native USB-Serial/JTAG (no external adapter) |

## Pin map

| GPIO | Function                      | Notes                              |
|------|-------------------------------|------------------------------------|
| 0    | LCD SPI SCLK                  |                                    |
| 1    | LCD DC                        |                                    |
| 2    | WS2812B RGB LEDs data         | 2 LEDs fed in parallel, see below  |
| 3    | I2C SDA (ES8311 control)      | internal pull-up enabled           |
| 4    | I2C SCL (ES8311 control)      |                                    |
| 5    | I2S DOUT  → codec (speaker)   |                                    |
| 6    | I2S WS / LRCK                 |                                    |
| 7    | I2S DIN   ← codec (mic)       |                                    |
| 8    | I2S BCLK                      |                                    |
| 9    | BOOT button                   | active low, also strapping pin     |
| 10   | I2S MCLK                      | MCLK used                          |
| 11   | Speaker amplifier (PA) enable | active high                        |
| 20   | LCD SPI CS                    |                                    |
| 21   | LCD SPI MOSI                  |                                    |

GPIO 12–17 are wired to the flash, GPIO 18/19 to USB.

## Display

- Controller GC9A01, round 240×240, RGB565
- SPI2_HOST, mode 0, 40 MHz, 8-bit commands and parameters, DMA auto
- No reset pin (use a software reset)
- BGR element order, **colors inverted**, **mirror X = true**, mirror Y = false, swap XY = false
- Two extra commands sent after init by the factory firmware:
  - `0x62`: `18 0D 71 ED 70 70 18 0F 71 EF 70 70`
  - `0x63`: `18 11 71 F1 70 70 18 13 71 F3 70 70`

## Audio

- Codec ES8311, I2C address `0x18` (7-bit), I2C port 0
- I2S standard mode, factory firmware runs at 24 kHz in and out, 16-bit
- One button only (BOOT, GPIO 9)

## LEDs and backlight

Confirmed with the vendor schematic (`Toy-AI-Core-C3-MINI.pdf`, from the board's wiki):

- GPIO 2 drives the DIN of a WS2812B on the main board, and the same line goes to the "RGB" connector, where
  the small RGB board carries a second WS2812B. Both receive the same data, so they always show the same colour.
- The LCD backlight is **not** on a GPIO: its cathode goes to ground through a 5.1 ohm resistor (R12), so it is
  always on at full brightness and cannot be dimmed.

Early versions of this firmware mistook GPIO 2 for a PWM backlight. A 20 kHz PWM on a WS2812B data line reads as
a stream of "1" bits, which latches both LEDs to full white. The firmware now sends "black" at boot; what the LEDs
do afterwards is set in `idf.py menuconfig` → *Round widget* → *RGB LEDs* (off by default).

## Board dimensions

From the vendor drawing: 30.03 x 30.00 mm PCB, 32.54 mm including the USB-C overhang, four mounting holes on a
26.05 mm square. All cable connectors are 1.25 mm pitch. The vendor 3D model (`Toy-AI-Core-C3-MINI.step`) is
published on the same wiki page.

## Restoring the factory firmware

A full 16 MB dump is kept locally (never committed). To restore it:

```
python -m esptool --port COMx write-flash 0 xiaozhi-factory-16MB.bin
```
