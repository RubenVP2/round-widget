# round-widget

Homemade firmware for the cheap **ESP32-C3 1.28" round-screen "AI toy" boards** sold on AliExpress
(GC9A01 240×240 display + ES8311 audio codec). It replaces the vendor's cloud voice-assistant firmware with a
fully local, sound-reactive desk widget: animated faces, clock, weather, beeps. No account, no vendor cloud.

> Status: early. Display, sound-reactive faces and beeps work. Wi-Fi setup hotspot, clock and weather are next.

## Features

- [x] GC9A01 round display with LVGL 9
- [x] Faces react to ambient sound, with automatic rotation
  - **Orbits**: three rings that spin faster and thicken with the volume
  - **Spectrum**: 48 radial bars with peak caps, lows at the bottom, highs at the top
  - **Orb**: a bubble that swells and shifts colour with the volume
- [x] Microphone analysis: loudness + 24-band spectrum from a homemade fixed-point FFT
  (the ESP32-C3 has no FPU), with per-band adaptive noise floor
- [x] Beeps and a boot chime through the speaker (amplifier powered only while playing)
- [x] Button: click = next face, long press = toggle auto rotation
- [ ] Homemade Wi-Fi setup hotspot (credentials stay on the device)
- [ ] Clock (NTP) and weather ([Open-Meteo](https://open-meteo.com), no API key)

## Hardware

See [docs/hardware.md](docs/hardware.md) for the full pin map. The board is not documented by the vendor; the
pins were recovered from the factory firmware.

## Build and flash

Requires [ESP-IDF](https://docs.espressif.com/projects/esp-idf/) v5.5.

```sh
idf.py set-target esp32c3
idf.py build
idf.py -p COMx flash monitor
```

**Back up the factory firmware first** if you may want it back:

```sh
python -m esptool --port COMx read-flash 0 ALL factory-backup.bin
```

## Privacy

Nothing is sent anywhere except NTP time requests and, once added, the weather request for the coordinates you
configure. Wi-Fi credentials and location are stored in the device's NVS, never in the source code.

## License

[MIT](LICENSE)
