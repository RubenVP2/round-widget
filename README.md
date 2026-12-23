# round-widget

Homemade firmware for the cheap **ESP32-C3 1.28" round-screen "AI toy" boards** sold on AliExpress
(GC9A01 240×240 display + ES8311 audio codec). It replaces the vendor's cloud voice-assistant firmware with a
fully local, sound-reactive desk widget: animated faces, clock, weather, beeps. No account, no vendor cloud.

> Status: early. Companion face, sound-reactive faces, sounds, Wi-Fi STA, and standalone Spotify Now Playing
> work. Wi-Fi setup hotspot, NTP clock, and weather are next: until then, time, weather and network state can
> also be set from the USB serial console.

## Features

- [x] GC9A01 round display with LVGL 9
- [x] **Companion** home face: a little creature with glowing eyes and moods
  - idle life: random blinks (sometimes double), glances around, curious squints
  - listens when the room gets louder, jumps when there is a bang, gets grumpy if startled too often
  - dances with happy "^ ^" eyes and blush, bouncing on the beats of music
  - gets drowsy after 2 min of silence, falls asleep after 4 (floating z's)
  - loves being petted (button), gets excited if you keep going; purrs while you hold the button, and a
    gauge fills on the edge: hold it to the end to put it to bed
  - a **listening glow** on the edge of the screen, coloured by what it hears (voice, music, a whistle, a knock,
    noise). The board has one microphone channel, so the glow's angle comes from the spectrum (lows at the
    bottom, highs at the top); `hearing_set_direction()` is ready for a two-microphone mod
  - follows a whistle with its eyes (higher note, higher look), then chirps the tune back
  - nods along when you talk, sways from side to side on the beats when it dances
  - a double clap: it winks, then its eyes turn into the time for a few seconds
  - sneezes now and then, yawns at bedtime
  - lives with the world: dawn, dusk and night glow at the bottom, dimmer eyes at night; rain drops sliding on
    the edge (it looks up at them), frost and shivers when cold, heavy lids and a warm glow when hot,
    lightning that makes it jump, three puzzled dots when the Wi-Fi is lost
  - chirps instead of beeps; the microphone ignores its own sounds
  - the mood logic (`pet_brain.c`) and the sound analysis (`hearing.c`) are plain C with no LVGL / ESP-IDF
    dependency
- [x] **Spotify Now Playing** (direct Wi-Fi + OAuth2 PKCE): polls Spotify from any device, wakes & dances to tracks (or listens to podcasts) even with headphones on, shows a track-change toast on the companion, and adds a dedicated **Music** face (`title`, `artist`, progress arc, equalizer)
- [x] Sound-reactive faces
  - **Halo**: a ring of 48 segments lit by the spectrum, and the listening glow
  - **Giant eye**: the pupil widens with the volume, the iris lights up by band, it looks toward new sounds
  - **Orbit clock**: hour and minute as two stars on their orbits, the seconds a comet on the edge
  - **Spectrum**: 48 radial bars with peak caps, lows at the bottom, highs at the top
  - **Orbits**: three rings that spin faster and thicken with the volume
  - **Orb**: a bubble that swells and shifts colour with the volume
  - **Music**: Spotify Now Playing (circular progress arc, equalizer bars, scrolling title & artist)
- [x] Microphone analysis: loudness + 24-band spectrum from a homemade fixed-point FFT
  (the ESP32-C3 has no FPU), with per-band adaptive noise floor; beats, knocks, pitch and the kind of sound
- [x] Chirps, a boot chime, a sneeze, a yawn and a purr through the speaker (amplifier powered only while playing)
- [x] The two RGB LEDs echo the screen: the listening glow or the eyes, a slow blue breath while it sleeps, a
  white flash when it jumps or winks (or always off: `idf.py menuconfig`)
- [x] One button:

  | Gesture      | Action                                                        |
  |--------------|---------------------------------------------------------------|
  | click        | pet the companion (or go back to it from another face)        |
  | double click | next face (other faces return to the companion after 30 s)    |
  | hold         | the companion purrs; a gauge fills on the edge                |
  | hold 2 s     | gauge full: companion goes to sleep / wakes up                |
- [x] USB serial console (`idf.py monitor`, then type `help`): `time 21:30`, `weather rain|cold|hot|storm|clear`,
  `net up|down|none`, `wifi`, `spotify`, `music`, `sneeze`, `yawn`, `clock`, `sleep`, `wink`, `face`, `btn`,
  `audio`, `led`, `sfx`, `screen`. See [docs/protocol.md](docs/protocol.md).
- [x] Local host tool ([tools/rw.py](tools/rw.py)): CLI (`--json` for automation/agents) + localhost web dashboard (`rw.py ui`)
  with auto port detection, `build`/`flash`/`monitor`, live 24-band audio & NVS threshold tuning, strip-based screen capture to PNG,
  LED/SFX testing, and declarative scripted demos (`tools/demos/`).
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

Or use the local host tool (uses ESP-IDF's Python + `pyserial`, auto-detects the ESP32-C3 USB port):

```sh
python tools/rw.py dev                  # build, flash and monitor in one command
python tools/rw.py ui                   # start local web UI (screen, 24-band audio, NVS tuning)
python tools/rw.py status --json        # machine-readable status
python tools/rw.py screenshot -o snap.png --round
python tools/rw.py demo run tools/demos/showcase.demo --out run.jsonl
```

**Back up the factory firmware first** if you may want it back:

```sh
python -m esptool --port COMx read-flash 0 ALL factory-backup.bin
```

## Spotify setup (standalone Wi-Fi)

1. In the [Spotify Developer Dashboard](https://developer.spotify.com/dashboard), create an app, enable **Web API**, and add **`http://127.0.0.1:8888/callback`** as a Redirect URI (Spotify forbids `localhost`).
2. Connect the board via USB and run from an activated ESP-IDF shell (or with ESP-IDF's Python, which includes `pyserial`) to provision Wi-Fi (**2.4 GHz only** — ESP32-C3 does not support 5 GHz) and Spotify once (stored in NVS):

```sh
python tools/rw.py wifi set "YOUR_24GHZ_SSID"
python tools/rw.py spotify login --client-id YOUR_SPOTIFY_CLIENT_ID
```

After that, the board runs standalone on Wi-Fi and reacts to playback from any Spotify device. Double-click the button to cycle to the **Music** face (`python tools/rw.py face music`) to keep Now Playing on screen.

## Privacy

Nothing is sent anywhere except Spotify Web API polling (`accounts.spotify.com` / `api.spotify.com`) once you link an account, plus NTP time requests and weather once added. Wi-Fi and Spotify credentials are stored in the device's NVS, never in the source code.

## License

[MIT](LICENSE)
