// round-widget case: a little creature for the ESP32-C3 1.28" round board
// (SpotPear Toy-AI-Core-C3-MINI + 1.28" GC9A01 display, battery, speaker).
//
//   head_front  face with the round window, ears (microphones), top button
//   head_back   back cover; holds the main board and the power button
//   body        sitting body: speaker, battery, USB-C board; the head sits on its neck
//   base        bottom plate with feet and the speaker grille
//   caps        two small button caps
//
// Units: mm. OpenSCAD 2021.01 or newer.
// One part:   openscad -D PART=\"head_front\" -o head_front.stl creature.scad
// See README.md in this folder.

PART = "assembly"; // assembly | head_front | head_back | body | base | caps | ghost

/* ---------- parts to double-check before ordering ---------- */
DISP_D   = 35.8;          // display glass outer diameter (1.28" GC9A01, typical)
DISP_T   = 2.0;           // display glass thickness
SPK      = [30, 20, 5.5]; // speaker box with its bracket: x, y, height
BTN      = 6.0;           // tactile switch body, square side
BTN_H    = 5.0;           // tactile switch height, plunger included
USB_PCB  = [22, 10];      // USB-C daughter board footprint (x = along the back wall)
USB_PITCH = 17;           // distance between its two mounting holes
MIC_D    = 6.0;           // electret microphone diameter
BAT      = [30, 25, 6];   // "602530" LiPo: 30 x 25 x 6

/* ---------- known: vendor drawing of the main board ---------- */
PCB       = 30.1;         // square board
PCB_T     = 1.0;
HOLE_PITCH = 26.05;       // mounting holes, square pattern
BACK_H    = 5.8;          // tallest part on the back side (cable connectors)
FRONT_H   = 4.6;          // tallest part on the front side (USB-C, mic connectors)
WIN_D     = 33.4;         // visible display area (vendor case window: 33)

/* ---------- shell ---------- */
HEAD_R   = 26;            // head outline radius
HEAD_D   = 19.5;          // head front part depth (cover not included)
COVER_T  = 1.6;
WALL     = 1.6;
FACE     = 1.4;           // face plate in front of the glass
EDGE_R   = 4;             // rounding of the face edge
LIP_H    = 2;
BODY     = [46, 36, 30];  // body width, depth, height
BODY_R   = 11;
NECK_D   = 12;            // neck tube, outer
NECK_IN  = 9;             // neck tube, inner: lets a 5-pin connector through
GAP      = 2;             // gap between head and body
FEET_H   = 3;             // lifts the body so the speaker can breathe
FIT      = 0.25;          // clearance between mating parts
PILOT    = 1.7;           // pilot hole for M2 self-tapping screws
SCREW    = 2.3;           // M2 clearance hole
SCREW_HEAD = 4.2;

$fn = 48;

/* ---------- derived ---------- */
BOARD_Y  = 1;                          // board centre, head frame
BOARD_Z0 = BACK_H + 0.4;               // board back face, above the cover
GLASS_Z0 = HEAD_D - FACE - DISP_T;     // glass back face
BOSS_X   = 22.4;                         // cover screws
NECK_Z   = HEAD_D / 2;
BOOT_Z   = 9;
EAR_Z0   = HEAD_D - 11;                // ears start here (they are 11 mm deep)
CUP_DEPTH = 1.0 + BTN_H;               // cap flange + switch
BIN      = [BODY[0] - 2 * WALL, BODY[1] - 2 * WALL];   // body inner footprint
SPK_Y    = -3;                         // speaker centre in the body
USB_Y    = BIN[1] / 2 - USB_PCB[1] / 2;
USB_POST = 3;
USB_Z    = COVER_T + USB_POST + PCB_T + 1.6;           // USB-C mouth centre height
BBOSS_X  = 19;

assert(GLASS_Z0 - (BOARD_Z0 + PCB_T + FRONT_H) >= 3, "no room for the display cable");
assert(CUP_DEPTH <= BOARD_Z0 - 0.2, "power switch too tall for the cover");

/* ---------- helpers ---------- */

// Extrude a 2D outline to height h, rounding the top edge with radius r.
module rounded_extrude(h, r, steps = 6) {
    if (r <= 0) linear_extrude(h) children();
    else {
        linear_extrude(h - r + 0.01) children();
        for (i = [0 : steps - 1]) {
            a0 = 90 * i / steps;
            a1 = 90 * (i + 1) / steps;
            translate([0, 0, h - r + r * sin(a0)])
                linear_extrude(r * (sin(a1) - sin(a0)) + 0.01)
                    offset(delta = -r * (1 - cos(a1))) children();
        }
    }
}

module rounded_rect(size, r) {
    offset(r = r) square([size[0] - 2 * r, size[1] - 2 * r], center = true);
}

// Rounded box with a flat bottom at z = 0 and rounded top edges.
module body_volume(size, r) {
    hull() {
        for (x = [-1, 1], y = [-1, 1]) {
            translate([x * (size[0] / 2 - r), y * (size[1] / 2 - r), 0]) cylinder(r = r, h = 0.01);
            translate([x * (size[0] / 2 - r), y * (size[1] / 2 - r), size[2] - r]) sphere(r = r, $fn = 32);
        }
    }
}

// Square cup that holds a tactile switch under a cap (opening toward -z).
module button_cup(depth) {
    w = BTN + 2 * FIT;
    difference() {
        translate([-w / 2 - 1.2, -w / 2 - 1.2, 0]) cube([w + 2.4, w + 2.4, depth]);
        translate([-w / 2, -w / 2, -0.01]) cube([w, w, depth + 0.02]);
    }
}

module ear2d(s) {
    hull() {
        translate([s * 14, 19]) circle(r = 7);
        translate([s * 20, 31]) circle(r = 4.5);
    }
}

module ears2d() { ear2d(1); ear2d(-1); }
module head2d() { circle(r = HEAD_R, $fn = 96); }

// Extrusion rounded on both the front and the back edge.
module rounded_extrude2(h, r) {
    intersection() {
        rounded_extrude(h, r) children();
        translate([0, 0, h]) mirror([0, 0, 1]) rounded_extrude(h, r) children();
    }
}

/* ---------- head (frame: z = 0 at the cover, face at z = HEAD_D, y up) ---------- */

module head_front() {
    difference() {
        union() {
            difference() {
                union() {
                    rounded_extrude(HEAD_D, EDGE_R) head2d();
                    // ears: thinner than the head, on its front half
                    translate([0, 0, EAR_Z0]) rounded_extrude2(HEAD_D - EAR_Z0, EDGE_R) ears2d();
                }
                translate([0, 0, -0.01])
                    rounded_extrude(HEAD_D - FACE + 0.01, EDGE_R - WALL) offset(delta = -WALL) head2d();
                translate([0, 0, EAR_Z0 + WALL])
                    rounded_extrude(HEAD_D - FACE - EAR_Z0 - WALL, EDGE_R - WALL) offset(delta = -WALL) ears2d();
            }
            // ring that centres the display glass, open at the bottom for its cable
            difference() {
                translate([0, 0, GLASS_Z0]) cylinder(d = DISP_D + 2 * FIT + 2.4, h = DISP_T + 0.3, $fn = 96);
                translate([0, 0, GLASS_Z0 - 0.1]) cylinder(d = DISP_D + 2 * FIT, h = DISP_T + 1, $fn = 96);
                translate([-8, -HEAD_R, GLASS_Z0 - 0.1]) cube([16, 10, DISP_T + 1]);
            }
            // bosses for the cover screws, with a cone so they print without support
            for (s = [-1, 1]) translate([s * BOSS_X, 0, 0]) {
                cylinder(d = 5, h = 6);
                translate([0, 0, 6]) cylinder(d1 = 5, d2 = 0.5, h = 3);
            }
            // top button: cup hanging from the top wall, between the ears
            translate([0, HEAD_R - WALL + 0.6, BOOT_Z]) rotate([90, 0, 0]) button_cup(CUP_DEPTH + 0.6);
        }
        // window, bevelled outward
        translate([0, 0, HEAD_D - FACE - 0.01])
            cylinder(d1 = WIN_D, d2 = WIN_D + 2 * FACE, h = FACE + 0.02, $fn = 96);
        // microphone holes, one per ear
        for (s = [-1, 1]) translate([s * 17, 25, HEAD_D - FACE - 1]) cylinder(d = 1.6, h = FACE + 2);
        // top button hole
        translate([0, HEAD_R - WALL - 1, BOOT_Z]) rotate([-90, 0, 0]) cylinder(d = 3.8, h = WALL + 4);
        // neck hole
        translate([0, -HEAD_R - 1, NECK_Z]) rotate([-90, 0, 0]) cylinder(d = NECK_D + 2 * FIT, h = WALL + 2);
        // screw pilots
        for (s = [-1, 1]) translate([s * BOSS_X, 0, -0.1]) cylinder(d = PILOT, h = 7);
    }
}

module head_back() {
    difference() {
        union() {
            translate([0, 0, -COVER_T]) linear_extrude(COVER_T) head2d();
            // lip that keys into the head
            difference() {
                linear_extrude(LIP_H) difference() {
                    offset(delta = -WALL - FIT) head2d();
                    offset(delta = -WALL - FIT - 1.2) head2d();
                }
                for (s = [-1, 1]) translate([s * BOSS_X, 0, -1]) cylinder(d = 5 + 2 * FIT + 0.6, h = LIP_H + 2);
            }
            // posts for the main board (its connector side faces the cover)
            for (x = [-1, 1], y = [-1, 1])
                translate([x * HOLE_PITCH / 2, BOARD_Y + y * HOLE_PITCH / 2, 0]) {
                    cylinder(d = 4.6, h = BOARD_Z0 - 2.5);
                    cylinder(d = 3.6, h = BOARD_Z0);
                }
            // power button cup, behind the middle of the board (no parts there)
            translate([0, BOARD_Y, 0]) button_cup(CUP_DEPTH);
        }
        for (x = [-1, 1], y = [-1, 1])
            translate([x * HOLE_PITCH / 2, BOARD_Y + y * HOLE_PITCH / 2, 1]) cylinder(d = PILOT, h = BOARD_Z0);
        for (s = [-1, 1]) translate([s * BOSS_X, 0, -COVER_T - 0.1]) {
            cylinder(d = SCREW, h = COVER_T + 1);
            cylinder(d1 = SCREW_HEAD, d2 = SCREW, h = (SCREW_HEAD - SCREW) / 2);
        }
        translate([0, BOARD_Y, -COVER_T - 0.1]) cylinder(d = 3.8, h = COVER_T + 1);
    }
}

/* ---------- body (z = 0 at the bottom of the shell) ---------- */

// Two toes under the belly; "grow" inflates them to carve room in the body.
module toes(grow) {
    for (s = [-1, 1]) hull() {
        translate([s * 14, -11, -FEET_H / 2 + 0.6]) scale([1, 1, 0.5]) sphere(r = FEET_H + grow, $fn = 24);
        translate([s * 15, -BODY[1] / 2 - 2, -FEET_H / 2 + 0.6]) scale([1, 1, 0.5]) sphere(r = 5 + grow, $fn = 32);
    }
}

module body() {
    difference() {
        union() {
            difference() {
                body_volume(BODY, BODY_R);
                translate([0, 0, -0.01])
                    body_volume([BIN[0], BIN[1], BODY[2] - WALL], BODY_R - WALL);
            }
            // neck
            translate([0, 0, BODY[2] - 1]) cylinder(d = NECK_D, h = 1 + GAP + WALL + 3);
            // bosses for the base screws
            for (s = [-1, 1]) translate([s * BBOSS_X, 0, COVER_T]) cylinder(d = 5, h = 7);
        }
        translate([0, 0, BODY[2] - WALL - 1]) cylinder(d = NECK_IN, h = WALL + GAP + 10);
        toes(FIT * 2);
        for (s = [-1, 1]) translate([s * BBOSS_X, 0, COVER_T + 1]) cylinder(d = PILOT, h = 8);
        // USB-C opening in the back wall
        translate([0, BODY[1] / 2 + 1, USB_Z]) rotate([90, 0, 0])
            hull() for (s = [-1, 1]) translate([s * (9.6 - 3.8) / 2, 0, 0]) cylinder(d = 3.8, h = WALL + 3);
    }
}

module base() {
    plate = [BIN[0] - 2 * FIT, BIN[1] - 2 * FIT];
    difference() {
        union() {
            linear_extrude(COVER_T) rounded_rect(plate, BODY_R - WALL - FIT);
            // speaker frame
            translate([0, SPK_Y, COVER_T - 0.2]) linear_extrude(2.7) difference() {
                square([SPK[0] + 2 * FIT + 2.4, SPK[1] + 2 * FIT + 2.4], center = true);
                square([SPK[0] + 2 * FIT, SPK[1] + 2 * FIT], center = true);
            }
            // posts with pins for the USB-C board
            for (s = [-1, 1]) translate([s * USB_PITCH / 2, USB_Y, COVER_T - 0.2]) {
                cylinder(d = 4, h = USB_POST + 0.2);
                cylinder(d = 1.8, h = USB_POST + 2.2);
            }
            // feet: two toes peeking out in front, one pad at the back
            toes(0);
            translate([0, BIN[1] / 2 - 6, -FEET_H]) cylinder(d = 8, h = FEET_H + 0.5);
        }
        // speaker grille
        for (x = [-12 : 3 : 12], y = [-6 : 3 : 6])
            if (x * x / 144 + y * y / 36 <= 1.05)
                translate([x, SPK_Y + y, -FEET_H - 1]) cylinder(d = 1.8, h = FEET_H + COVER_T + 2, $fn = 12);
        for (s = [-1, 1]) translate([s * BBOSS_X, 0, -FEET_H - 1]) {
            cylinder(d = SCREW, h = FEET_H + COVER_T + 2);
            translate([0, 0, 0]) cylinder(d = SCREW_HEAD, h = FEET_H + 1);
        }
    }
}

module cap() {
    cylinder(d = BTN - 0.4, h = 1.0);
    cylinder(d = 3.4, h = 1.0 + WALL + 1.2);
}

/* ---------- placement ---------- */

HEAD_ZC = BODY[2] + GAP + HEAD_R;
module place_head() translate([0, NECK_Z, HEAD_ZC]) rotate([90, 0, 0]) children();

// The electronics, for checking fits.
module ghost_head() {
    translate([0, 0, GLASS_Z0]) cylinder(d = DISP_D, h = DISP_T, $fn = 96);
    translate([0, BOARD_Y, BOARD_Z0]) {
        translate([-PCB / 2, -PCB / 2, 0]) cube([PCB, PCB, PCB_T]);
        translate([-12, -12, PCB_T]) cube([24, 24, FRONT_H]);
        // connector rows along the edges of the back side
        for (r = [0, 90, 180, 270]) rotate(r) translate([-11, PCB / 2 - 4.5, -BACK_H]) cube([22, 4, BACK_H]);
    }
    translate([0, BOARD_Y, 1]) translate([-BTN / 2, -BTN / 2, 0]) cube([BTN, BTN, BTN_H]);
}
module ghost_body() {
    translate([0, SPK_Y, COVER_T]) translate([-SPK[0] / 2, -SPK[1] / 2, 0]) cube(SPK);
    translate([0, SPK_Y, COVER_T + SPK[2] + 1]) translate([-BAT[0] / 2, -BAT[1] / 2, 0]) cube(BAT);
    translate([0, USB_Y, COVER_T + USB_POST]) translate([-USB_PCB[0] / 2, -USB_PCB[1] / 2, 0])
        cube([USB_PCB[0], USB_PCB[1], PCB_T]);
}

module print_layout() {
    // head front prints face down
    translate([-60, 0, HEAD_D]) rotate([180, 0, 0]) head_front();
    translate([0, 0, COVER_T]) head_back();
    translate([60, 0, 0]) body();
    translate([0, 60, FEET_H]) base();
    for (i = [0, 1]) translate([60 + i * 10, 60, 0]) cap();
}

if (PART == "head_front") rotate([180, 0, 0]) translate([0, 0, -HEAD_D]) head_front();
else if (PART == "head_back") translate([0, 0, COVER_T]) head_back();
else if (PART == "body") body();
else if (PART == "base") translate([0, 0, FEET_H]) base();
else if (PART == "caps") for (i = [0, 1]) translate([i * 10, 0, 0]) cap();
else if (PART == "print") print_layout();
else if (PART == "none") { }
else if (PART == "show") {
    // Presentation render: the companion's eyes on a black screen.
    // uses the exported STLs (stl/), which preview cleanly
    color("whitesmoke") place_head() translate([0, 0, HEAD_D]) rotate([180, 0, 0]) import("stl/head_front.stl");
    color("whitesmoke") place_head() translate([0, 0, -COVER_T]) import("stl/head_back.stl");
    color("whitesmoke") import("stl/body.stl");
    color("lightgray") translate([0, 0, -FEET_H]) import("stl/base.stl");
    place_head() {
        color("black") translate([0, 0, GLASS_Z0 - 0.3]) cylinder(d = DISP_D, h = DISP_T, $fn = 96);
        color("cyan") for (s = [-1, 1]) translate([s * 6.5, 1, HEAD_D - FACE - 0.25])
            linear_extrude(0.1) offset(r = 2.5) square([4, 10], center = true);
    }
}
else if (PART == "ghost") { place_head() ghost_head(); translate([0, 0, 0]) ghost_body(); }
else {
    color("white") place_head() head_front();
    color("gainsboro") place_head() head_back();
    color("white") body();
    color("gainsboro") base();
    %place_head() ghost_head();
    %ghost_body();
}
