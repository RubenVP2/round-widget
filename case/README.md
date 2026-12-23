# Case: three cardboard robots

Three original robots with the round display as their face. Pick one: they all hold the same electronics and need
no 3D printer, only an A4 printer, a shipping box, a cereal box, a cutter and white glue.

![Hublot, Veilleuse and Ondine](robots.png)

| | [Hublot](hublot/montage.md) | [Veilleuse](veilleuse/montage.md) | [Ondine](ondine/montage.md) |
|---|---|---|---|
| | ![Hublot](hublot/front.png) | ![Veilleuse](veilleuse/front.png) | ![Ondine](ondine/front.png) |
| Who | a deep-sea diver in lead boots | a lantern on three legs | a portable radio |
| Pet button | the valve on the helmet | the finial on the roof | the key on the top |
| Pieces to cut | 46 | 32 | 37 |
| Steps | 23 | 19 | 19 |
| Estimated weight | 56 g | 52 g | 52 g |
| Pick it for | the most character | the fewest pieces | flat, simple shapes |
| Templates | [PDF](hublot/patrons-a4.pdf) | [PDF](veilleuse/patrons-a4.pdf) | [PDF](ondine/patrons-a4.pdf) |

Veilleuse also needs a sheet of tracing paper for its windows. The assembly guides and the names on the pieces are
in French.

> **Status: designed on a computer, never built yet.** Fit, strength and stability are calculated, not tested.

## Before cutting anything

1. **Measure your parts.** The templates assume a 35.8 mm display glass, a 30 x 20 x 5.5 mm speaker and 3 mm
   corrugated board. The speaker, the glass, the small USB-C board and the push button are assumed sizes, not
   measured ones; so are the cable lengths.
2. **Print at 100 %**, without "fit to page", and check the 50 mm bar on each sheet with a ruler.
3. **Test the electronics on the table**, then unplug the battery before assembling.

## Battery

Never pinch, pierce, bend or hot-glue the LiPo cell. Plug it in last, have someone competent check the wiring, and
stay next to the robot for its first charge, on a surface that does not burn.

## Sources

`source/` holds each robot's model as Partdown text (`main.asm.txt` places the parts, one `.part.txt` per part), made
with the 3D Builds artifact type of claude.ai. Changing a size there means exporting the templates again.

The previous 3D-printable creature is still in the git history, up to commit `620322f`.
