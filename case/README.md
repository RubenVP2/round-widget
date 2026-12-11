# Case: a little creature

A sitting creature whose face is the round display. Parametric OpenSCAD model: [`creature.scad`](creature.scad).

![three-quarter view](img/three_quarter.png)

| Front | Back |
|-------|------|
| ![front](img/front.png) | ![back](img/back.png) |

About 52 mm wide and 95 mm tall, ears included.

> **Status: first draft, not printed yet.** Check the values marked *to double-check* (below) against your parts
> before ordering a print.

## Parts

| File | Part | Contains |
|------|------|----------|
| `stl/head_front.stl` | face, ears, top button | display glass, top button (the "pet" button), one microphone per ear |
| `stl/head_back.stl`  | back of the head | main board on 4 posts, power button |
| `stl/body.stl`       | body with the neck | battery, USB-C board (port at the back) |
| `stl/base.stl`       | bottom plate with feet | speaker, firing down through a grille |
| `stl/caps.stl`       | 2 button caps | |

![parts laid out for printing](img/parts.png)

All parts are already oriented for printing (the face lies face down).

## Hardware

- 4 x M2 x 4 mm self-tapping screws: main board on the back cover
- 2 x M2 x 6 mm: back cover into the head
- 2 x M2 x 6 mm: base into the body
- Double-sided foam tape (display glass, speaker, battery), a drop of hot glue (microphones, switches)

## Printing

Any service works. For a toy this small, **MJF / SLS nylon (PA12)** or **resin (SLA)** give the cleanest result
and need no support work on your side. Plain FDM in PLA also works: 0.2 mm layers, 3 walls; the ears and the
button cups are designed to print without supports.

## Assembly

1. Head: put the display glass in its ring, face down, with foam tape. Fold its cable down to the board.
2. Push a cap through the top hole from the inside, then the tactile switch under it, into the cup. Same for the
   power button on the back cover. Wire them to the board's *BOOT K-K+* and *PWR K-K+* connectors.
3. Glue a microphone behind the small hole of each ear.
4. Screw the board on the back cover posts, connector side toward the cover.
5. Body: speaker in the base frame, USB-C board on the two pins (port through the back wall), battery on top
   of the speaker with foam tape.
6. Pass the speaker, battery and USB cables through the neck, plug them into the board, close the head and the
   base.

The main board's own USB-C port stays inside the head. If the small USB-C board only charges and does not carry
data, flash the firmware with the back cover open.

## Values to double-check

They sit at the top of `creature.scad`. Change one, then re-export:

| Parameter | Default | What it is |
|-----------|---------|------------|
| `DISP_D`, `DISP_T` | 35.8, 2.0 | display glass diameter and thickness |
| `SPK` | 30 x 20 x 5.5 | speaker with its bracket |
| `BTN`, `BTN_H` | 6, 5 | tactile switch body and height |
| `USB_PCB`, `USB_PITCH` | 22 x 10, 17 | USB-C board footprint and hole spacing |

Known for sure (vendor drawing): main board 30 x 30 mm, holes on a 26.05 mm square, battery 30 x 25 x 6 mm.

## Rebuild

```sh
openscad -D 'PART="head_front"' -o stl/head_front.stl creature.scad   # also head_back, body, base, caps
openscad -D 'PART="show"' --viewall --autocenter -o img/front.png creature.scad
```

`PART="assembly"` (the default) shows everything in place with the electronics as transparent ghosts.
