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

1. **Lay your parts on the printed templates.** The display holder is drawn for the usual bare 1.28" GC9A01 module:
   35.6 mm wide, 37.7 mm tall with the chin where its cable leaves, 1.6 mm thick. That comes from
   [a datasheet of the same panel type](https://www.farnell.com/datasheets/3799732.pdf), with the same 18-pin cable,
   not from the kit's vendor. The 30 x 20 x 5.5 mm speaker, the small USB-C board, the push button, the cable lengths
   and the 3 mm corrugated board are assumptions.
2. **Print at 100 %**, without "fit to page", and check the 50 mm bar on each sheet with a ruler.
3. **Test the electronics on the table**, then unplug the battery before assembling.

## Battery

Never pinch, pierce, bend or hot-glue the LiPo cell. Plug it in last, have someone competent check the wiring, and
stay next to the robot for its first charge, on a surface that does not burn.

## Sources

`source/` holds each robot's model as Partdown text (`main.asm.txt` places the parts, one `.part.txt` per part), made
with the 3D Builds artifact type of claude.ai. Changing a size there means exporting the templates again.

The previous 3D-printable creature is still in the git history, up to commit `620322f`.
