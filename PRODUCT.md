# Product

<!-- impeccable:product-schema 1 -->

## Platform

Embedded: ESP32-C3 firmware (C, ESP-IDF 5.5, LVGL 9) on a 240×240 round GC9A01 display. Design prototypes are
built as web pages that simulate the screen.

## Users

The maker and the people around their desk. The widget sits on a desk, glanced at rather than operated, and
reacts to the room on its own. It is touched through a single button.

## Product Purpose

A homemade, fully local desk companion: a little creature whose face is the round screen and that reacts to
sound, touch and, later, to time, weather and presence. It replaces the vendor's cloud voice-assistant firmware.

## Positioning

Everything goes through the creature. Time, weather, music and presence become behaviours of the companion
(it yawns at bedtime, shivers when it is cold, puts headphones on for music). There is one creature and one
screen: no information screens to page through.

## Operating Context

- Inputs: one microphone channel (level, 24-band spectrum, onsets); one button (click, double click, long
  press); Wi-Fi (planned: NTP time, Open-Meteo weather, maybe Wi-Fi CSI presence).
- Outputs: the round screen, a small speaker (tone glides today), two WS2812B LEDs that always share one colour.

## Capabilities and Constraints

- ESP32-C3 at 160 MHz, no FPU, ~400 KB SRAM, no PSRAM. SPI display at 40 MHz; the UI runs at 25 fps.
  Full-screen redraws are expensive: prefer small dirty areas and precomputed glow sprites.
- The microphone is a single channel: both MIC connectors feed one differential input of the ES8311. The
  direction of a sound cannot be measured. The "glow that follows the sound" takes an angle input, fed today
  by the spectrum, open to a real direction if two I2S MEMS mics are added later.
- No battery or charging measurement reaches the chip. The backlight is always on; IPS black is not true black.
- Undecided: whether to try Wi-Fi CSI presence detection (experimental).

## Brand Commitments

- Companion look: black screen, two cream eyes (#ffe7bd) with brown pupils, a small mouth, coral freckles,
  floating z's. Pompom headphones in the album's colour when music plays.
- Moods so far: idle, listen, surprised, happy, excited, dance, grumpy, drowsy, sleep, waking.
- Original design, not a copy of any existing toy or character.
- Privacy first: nothing leaves the device except NTP and the weather request.

## Product Principles

1. The creature first: a new signal becomes a behaviour before it becomes a screen.
2. Honest sensing: never fake a capability the hardware lacks; design so a real sensor can plug in later.
3. Alive at rest: idle life (blinks, glances) matters as much as reactions.
4. Every gesture has its sound and its light: screen, speaker and LEDs move together.
