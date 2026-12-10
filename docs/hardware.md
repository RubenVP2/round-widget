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
| 2    | LCD backlight                 | PWM (LEDC)                         |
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

## LEDs

The two white LEDs stay lit even with the backlight off and the codec stopped: they are wired to the power
rail and cannot be controlled from software. Cover them, or remove their series resistor, to turn them off.

## Restoring the factory firmware

A full 16 MB dump is kept locally (never committed). To restore it:

```
python -m esptool --port COMx write-flash 0 xiaozhi-factory-16MB.bin
```
