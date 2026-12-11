# round-widget

Homemade firmware for the cheap **ESP32-C3 1.28" round-screen "AI toy" boards** sold on AliExpress
(GC9A01 240×240 display + ES8311 audio codec). It replaces the vendor's cloud voice-assistant firmware with a
fully local, sound-reactive desk widget: animated faces, clock, weather, beeps. No account, no vendor cloud.

> Status: early. Companion face, sound-reactive faces and sounds work. Wi-Fi setup hotspot, clock and weather
> are next.

## Features

- [x] GC9A01 round display with LVGL 9
- [x] **Companion** home face: a little creature with glowing eyes and moods
  - idle life: random blinks (sometimes double), glances around, curious squints
  - listens when the room gets louder, jumps when there is a bang, gets grumpy if startled too often
  - dances with happy "^ ^" eyes and blush, bouncing on the beats of music
  - gets drowsy after 2 min of silence, falls asleep after 4 (floating z's)
  - loves being petted (button), gets excited if you keep going
  - chirps instead of beeps; the microphone ignores its own sounds
  - the mood logic (`pet_brain.c`) is plain C with no LVGL / ESP-IDF dependency
- [x] Sound-reactive faces
  - **Spectrum**: 48 radial bars with peak caps, lows at the bottom, highs at the top
  - **Orbits**: three rings that spin faster and thicken with the volume
  - **Orb**: a bubble that swells and shifts colour with the volume
- [x] Microphone analysis: loudness + 24-band spectrum from a homemade fixed-point FFT
  (the ESP32-C3 has no FPU), with per-band adaptive noise floor
- [x] Beeps and a boot chime through the speaker (amplifier powered only while playing)
- [x] The two RGB LEDs are off by default, or glow with the companion's eye colour (`idf.py menuconfig`)
- [x] One button:

  | Gesture      | Action                                                        |
  |--------------|---------------------------------------------------------------|
  | click        | pet the companion (or go back to it from another face)        |
  | double click | next face (other faces return to the companion after 30 s)    |
  | long press   | companion goes to sleep / wakes up                            |
- [ ] Homemade Wi-Fi setup hotspot (credentials stay on the device)
- [ ] Clock (NTP) and weather ([Open-Meteo](https://open-meteo.com), no API key)

## Hardware

See [docs/hardware.md](docs/hardware.md) for the full pin map. The pins were first recovered from the factory
firmware, then checked against the vendor schematic.

## Case

A 3D-printable case shaped like a little sitting creature, with the display as its face: see [case/](case/README.md).

<img src="case/img/three_quarter.png" width="240" alt="the case">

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
