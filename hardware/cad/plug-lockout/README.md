# Plug lockout

A bottom housing whose lower cavity takes the wall plug of an appliance, with
the cord running out through a slot in the end wall. The slot is wider than
the cord and narrower than any plug body, so while the top housing is locked
on, the plug stays inside and the appliance cannot be plugged in. The top of
the part is the original `bottom-housing.step`, unchanged apart from the
slot and an emergency key hole, so the stock top housing slides on, latches
and detects it exactly as before. The original's emergency escape, a plug in
the floor under the latch, is covered by this part, so it has the phone
vault's bypass instead: a 2.5 mm hex key pushed straight in through a marked
hole in the side wall turns the latch out.

![Plug lockout renders](plug-lockout-render.png)

![Sections with a large plug envelope and the cord](plug-lockout-sections.png)

## Use

1. With the box unlocked and the top housing off, drop the plug into the
   cavity through the opening and slide the cord down the slot until it sits
   at the bottom, level with the cavity floor.
2. Slide the top housing on and lock it. The top housing closes the upper end
   of the slot.

## Dimensions

| | mm |
| --- | --- |
| Height (part alone, as printed) | 88.5 |
| Height with the top housing on | about 112 |
| Footprint | 60 x 121, the same as the original |
| Opening through the lock interface | 48 x 89.5 |
| Cavity below the opening | 52 x 113 |
| Usable depth, slide-channel floor to cavity floor | 80 |
| Cord slot | 8.5 wide, from the slide-channel floor down to the cavity floor, at the USB end |
| Emergency key hole | 2.8 hex across flats, through the 7 mm side wall at the latch |
| Skin over the key hole | 0.45 (one extrusion line), at the floor of a 5.4 wide, 0.8 deep dimple |

## Why these numbers

The slot sits on the end wall under the USB port because the long walls carry
the slide rails at the top, and a slot there would cut a rail. The latch end
keeps its wall whole.

The slot has to be wide enough for the cord and narrower than the thinnest
way a plug can be turned to fit through it (US NEMA 1-15 and 5-15 assumed):

| | mm |
| --- | --- |
| 18/3 SJT round cord (lamps, small appliances) | about 7.4 |
| 16/3 SJT round cord (heaters, vacuums, power tools) | about 8.0 to 8.4 |
| Flat SPT-2 lamp cord | about 4 x 8.5, passes on edge |
| **Slot** | **8.5** |
| Thinnest plug bodies (flat, low profile) | about 9.5 to 11 |
| Ordinary molded plugs | 15 to 30 |

Cords heavier than 16 AWG (14/3, about 9.5 mm) do not fit. Raise `SLOT_W` in
the `Params` sheet for those, keeping it below the thickness of the plug you
want to hold. FDM slots usually print 0.1 to 0.2 mm narrow, which only makes
the plug side safer; check that the cord slides in before relying on it.

The cavity takes a 62 x 45 x 32 mm envelope (a large heater or vacuum plug,
blades included) standing on the floor, and a 46 x 40 x 24 mm right-angle
plug; both pass the opening. Plugs with a built-in GFCI or ALCI block (hair
dryers) are usually larger than the 48 mm opening and do not fit.

The slot opens the cavity to the outside, as the phone vault's windows do.
It gives no reach to the latch, which sits behind a separate wall at the
other end.

## What changed against the original bottom housing

- Everything above `CUT_Z` (Z 41, the floor of the latch slot) is the
  original part except the opening, the cord slot, the back magnet pocket,
  the emergency key hole with its dimple and marking, and two fills. The
  build checks this, and checks that the top housing, locking latch and PCB
  cover overlap the part no more than the original (they do not overlap
  either).
- The original's escape plug sat just below `CUT_Z`, under the latch, so
  this part replaces it with the emergency bypass described below.
- The key tray is replaced by an opening into the cavity, then a transition
  out to 4 mm walls. No transition face is flatter than 45 degrees.
- **The back magnet goes in from the top**, in a pocket the same size and
  depth as the front magnet pocket, at the same XY as before, the same as the
  phone vault. Install it south side up, as the assembly guide says.
- The old bore under that magnet and the stand clip slot are filled; below
  the cut they would have been sealed voids. The stand does not fit this part.
- The base is flat for glued rubber feet.

## Emergency bypass

![The phone vault's bypass, which this part repeats: the dimple and caution sign on the side face, the key's push on the latch, and the key under the top housing's rail](../phone-vault/phone-vault-escape.png)

The original bottom housing has an escape that is not in the assembly guide: a
plug in the floor under the latch slot, cut free by 0.3 mm slits and held only
by the first printed layer. This part covers that floor, so it carries the
phone vault's bypass, at the same place and with the same parameters (the
figure above is from the phone vault; the side face and latch end are the
same here). See the phone vault README for why a push into the side of the
latch works where a push from below jams.

- The hole is in the long side at the latch end, at the latch's free edge,
  right under the seam with the top housing. Its top flat is level with the
  floor of the groove the top housing's rail slides in, so a key in it passes
  just under the rail and meets the latch low down.
- It is a hexagon 2.8 mm across flats with a flat on top, so a 2.5 mm key
  goes in flat side up and cannot turn, and runs 5.75 mm through the wall
  into the latch slot.
- The outside of the hole is a shallow cone, a dimple 5.4 mm across and
  0.8 mm deep, so the spot shows and the end of the key finds the hole. A
  0.45 mm skin at the dimple's floor closes the hole; the key punches through
  it, so a used bypass shows.
- The only marking is a caution sign under the dimple, a 7 mm triangle with
  its exclamation mark left standing, and a line from its tip up to the
  dimple, sunk 0.4 mm.

To use it, stand the box on its base and find the dimple, on the long side
near the latch end just under the top housing, with the caution sign and its
line below it:

1. Hold a 2.5 mm hex key by its short arm, put the end of the long arm in the
   dimple with a flat side up, and push it through the skin.
2. Push it straight in, level and lifted against the top of the hole, until
   about 26 mm of it is inside. It bears on the latch's side low down and
   turns the latch up out of its slot, back-driving the motor.
3. Hold the key there, still level, and slide the top housing off. The plug
   then lifts out of the cavity.

Once the skin is broken the hole stays open, so print a new part.

The build simulates the key's push on the latch's real section with friction
and gets the same results as the phone vault:

| Key | Latch turned | Jams above friction |
| --- | --- | --- |
| 2.5 mm hex, flat up, held up against the top of the hole | 38.7 deg | 0.87 |
| 2.5 mm hex, flat up, resting on the bottom of the hole | 37.0 deg | 0.71 |

The top housing slides off without touching the far slot wall once the latch
is turned 38.5 degrees, which the held-up key reaches; left resting, the
latch dips 0.25 mm below the far wall's top and rides over it on its 1 mm
chamfered edge. The key's way in is clear of everything but the latch at
both heights. How hard the motor's gearbox is to turn backward is the one
thing to find out on the bench. The phone vault's
`phone-vault-escape-test-print.stl` has the same lid interface, key hole and
marking, so a test print of it checks this bypass too.

## Printing

Print upright on the base, opening up, the same way up as the original bottom
housing. Below the interface no downward-facing surface is steeper than 45
degrees (the build measures 0 mm²) and the slot's rounded end faces up, so no
supports are needed. At 88.5 mm tall it fits every Bambu printer, including
the A1 mini.

The only bridges are short: the key hole's flat top spans 1.6 mm, and the
layer above the sunk sign and line spans their 0.4 mm depth. The skin over
the key hole is 0.45 mm, one line with a 0.4 mm nozzle; keep the Arachne
wall generator (the Bambu default) so the slicer prints it rather than
dropping it, and check in the preview that it is there.

## Regenerating

`build_freecad.py` builds `plug-lockout.FCStd` (a `Params` spreadsheet drives
the features by expression, every sketch is fully constrained) and writes
`hardware/cad/plug-lockout.step` (housing frame) and
`hardware/cad/plug-lockout-print.stl` (base on Z = 0). Both exports are
gitignored.

```
LKBX_CAD_DIR=/path/to/real/step/files freecadcmd build_freecad.py
```

`LKBX_CAD_DIR` must hold real copies of `bottom-housing.step`,
`top-housing.step` and `lockbox-assembly.step` when the Git LFS copies are not
checked out. The bypass is driven by the `KEY_*`, `LATCH_SLOT_X0` and
`MARK_DEPTH` parameters, kept equal to the phone vault's; the sign and line,
the key sizes and the check limits are constants near the top of the script.
