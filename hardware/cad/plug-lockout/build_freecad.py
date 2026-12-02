"""Parametric FreeCAD model of the plug lockout: a bottom housing for a wall plug.

The plug lockout replaces the key tray of ``bottom-housing.step`` with a
cavity that takes the plug of a mains appliance. Its cord runs out through a
narrow slot in the end wall. The slot is wider than the cord and narrower than
any plug body, so while the top housing is locked on, the plug cannot come
out and the appliance cannot be plugged in. The top of the part is the
original bottom housing, unchanged except for the slot and the emergency key
hole, so the stock top housing slides on, latches and detects it exactly as
before.

Run headless with FreeCAD 1.0:

    freecadcmd build_freecad.py

The Onshape exports in ``hardware/cad/`` are Git LFS files. If they are not
checked out, point ``LKBX_CAD_DIR`` at a folder that holds real copies of
``bottom-housing.step``, ``top-housing.step`` and ``lockbox-assembly.step``.

Creates ``plug-lockout.FCStd`` next to this script and writes, into
``hardware/cad/`` (gitignored, regenerate them from the FCStd):

    plug-lockout.step        the part in the housing frame (mates with top-housing.step)
    plug-lockout-print.stl   the part in print orientation, base on Z = 0

Document contents:

    Params      spreadsheet of the tunable dimensions; features read them by expression
    BottomHousingImport / InterfaceCut / Interface
                the Onshape bottom housing, and the part of it above CUT_Z
                (rails, latch slot, magnets) that this part keeps
    PlugLockout PartDesign body on that interface: outer wall pad, fills for
                the two features the old part opened through its underside, the
                top-entry back magnet pocket, the opening, the 45 degree
                transition loft, the cavity, the cord slot and the emergency
                bypass: a hex key hole through the side wall beside the latch,
                under a punch-through skin in a small dimple, with a caution
                sign and a line leading to it sunk into that face
    References  plug envelopes in the cavity and the cord in its slot

The emergency bypass is the phone vault's, at the same place and with the
same parameters. It replaces the escape of the original bottom housing,
whose plug in the floor under the latch this part covers. A 2.5 mm hex key,
flat side up, goes straight in through a hex hole in the side wall beside
the latch, just under the lid's rail, and turns the latch out of the slot;
the lid then slides off. The build simulates that push with friction and
checks the key's way in and the slide-off in 3D. The hole is closed by a
one-line skin at the floor of a shallow dimple that the key punches
through, so using the bypass leaves a mark.

Coordinates are the top-housing STEP frame: Z is depth from the screen face
(it grows toward the print bed), Y runs along the housing length and X across
its width, in millimetres. The part prints upright on its base, the same way
up as the original bottom housing.
"""

import math
import os
import sys
from pathlib import Path

import FreeCAD as App
import Import
import Mesh  # noqa: F401  (registers the STL writer)
import MeshPart
import numpy as np
import Part
import Sketcher

try:
    HERE = Path(__file__).resolve().parent
except NameError:  # freecadcmd may run the file without __file__
    HERE = Path([a for a in sys.argv if a.endswith(".py")][0]).resolve().parent
OUT_DIR = HERE.parent
CAD_DIR = Path(os.environ.get("LKBX_CAD_DIR", str(OUT_DIR)))
BOTTOM_SOURCE = CAD_DIR / "bottom-housing.step"
TOP_SOURCE = CAD_DIR / "top-housing.step"
ASSEMBLY = CAD_DIR / "lockbox-assembly.step"
DOC_OUT = HERE / "plug-lockout.FCStd"
PART_OUT = OUT_DIR / "plug-lockout.step"
PART_STL = OUT_DIR / "plug-lockout-print.stl"
STL_LINEAR_DEFLECTION = 0.01
STL_ANGULAR_DEFLECTION = 0.1

V = App.Vector

# --------------------------------------------------------------------------
# Parameters. Every row becomes a spreadsheet cell with an alias of the same
# name; features reference them by expression so they can be tuned in FreeCAD.
# --------------------------------------------------------------------------
PARAMS = [
    ("TOP_FACE_Z", 28.70, "Floor of the slide channel, where the old key tray started"),
    ("CUT_Z", 41.00, "The original part is kept above this plane (latch slot floor)"),
    ("OUTER_X", 30.00, "Half width of the housing outline"),
    ("OUTER_Y", 60.50, "Half length of the housing outline"),
    ("OUTER_R", 5.00, "Corner radius of the housing outline"),
    ("WALL", 4.00, "Wall thickness below the transition"),
    ("OPEN_X", 24.00, "Half width of the opening through the interface"),
    ("OPEN_Y0", -42.50, "Latch end of the opening (5 mm clear of the latch slot)"),
    ("OPEN_Y1", 47.00, "Magnet end of the opening (2.7 mm clear of the back magnet)"),
    ("OPEN_R", 3.00, "Opening corner radius"),
    ("CAVITY_DEPTH", 80.00, "Usable depth from TOP_FACE_Z to the cavity floor"),
    ("FLOOR_T", 3.00, "Base thickness under the cavity"),
    ("TRANSITION_EXTRA", 2.00, "Extra height that keeps the transition corners under 45 degrees"),
    ("SLOT_W", 8.50, "Cord slot width: passes 18 and 16 AWG cord (up to about 8.4 mm), stops any plug body 9 mm or thicker"),
    ("SLOT_X", 0.00, "Cord slot centre across the end wall"),
    ("SLOT_Y0", 44.00, "Inner end of the cord slot cut (inside the opening)"),
    ("SLOT_Y1", 64.00, "Outer end of the cord slot cut (outside the end wall)"),
    ("MAG_X", -20.70, "Back magnet centre, from bottom-housing.step"),
    ("MAG_Y", 51.85, "Back magnet centre, from bottom-housing.step"),
    ("MAG_R", 2.175, "Back magnet pocket radius, the same as the front magnet pocket"),
    ("MAG_FLOOR_Z", 34.75, "Back magnet pocket floor, the same depth as the front magnet pocket"),
    ("KEY_Y", -51.00, "Key hole centre along the length: the middle of the latch's uniform section"),
    ("KEY_Z", 30.05, "Key hole centre depth: its top flat is just under the lid's rail, level with the latch's lower corner"),
    ("KEY_AF", 2.80, "Key hole across flats, flats top and bottom: a 2.5 mm hex key, flat up, plus 0.3 mm"),
    ("KEY_SKIN", 0.45, "Skin over the key hole (one extrusion line), at the dimple's floor; the key punches through it"),
    ("KEY_DIMPLE_R", 2.70, "Radius at the side face of the conical dimple over the key hole"),
    ("KEY_DIMPLE_DEPTH", 0.80, "Depth of the dimple over the key hole"),
    ("LATCH_SLOT_X0", -23.00, "Side wall of the latch slot the key comes through, from bottom-housing.step"),
    ("MARK_DEPTH", 0.40, "Depth of the caution sign and the line leading to the key hole"),
    ("INNER_X", "=OUTER_X - WALL", "Half width of the cavity"),
    ("INNER_Y", "=OUTER_Y - WALL", "Half length of the cavity"),
    ("INNER_R", "=OUTER_R - WALL", "Cavity corner radius, concentric with the outline"),
    ("TRANSITION_Z", "=CUT_Z + INNER_Y + OPEN_Y0 + TRANSITION_EXTRA", "Bottom of the opening-to-cavity transition (about 41 degrees at the latch end)"),
    ("FLOOR_Z", "=TOP_FACE_Z + CAVITY_DEPTH", "Cavity floor"),
    ("BASE_Z", "=FLOOR_Z + FLOOR_T", "Underside of the base, on the print bed"),
    ("SLOT_R", "=SLOT_W / 2", "Radius of the slot's rounded end"),
    ("SLOT_END_Z", "=FLOOR_Z - SLOT_R", "Centre of the slot's rounded end; the cord rests level with the cavity floor"),
    ("SLOT_TOP_Z", "=TOP_FACE_Z - 1 mm", "Top of the cord slot sketch, above the slide channel floor"),
]
P = {}
for _name, _value, _note in PARAMS:
    if isinstance(_value, str):
        _expr = _value[1:].replace(" mm", "")
        for _k in sorted(P, key=len, reverse=True):
            _expr = _expr.replace(_k, repr(P[_k]))
        P[_name] = float(eval(_expr))  # noqa: S307 - formulas above are our own
    else:
        P[_name] = _value

# Features of the original part that opened through its underside; below
# CUT_Z the part closes them, so they are filled instead of left as voids.
OLD_MAG_HOLE = dict(r=2.40, z0=30.70)  # back magnet bore, pressed from below
OLD_STAND_SLOT = dict(x=(-4.4, 4.4), y=(-47.2, -44.1), z0=36.40)  # stand clip slot

# Emergency bypass, the same as the phone vault's. The latch turns about the
# N20 shaft, an axis along Y. The build fits the axis to the shaft bore in
# this section of the latch, where its profile is uniform; positive angles
# turn its tip toward +X, out of the slot.
LATCH_SECTION_Y = -51.0
# Key checks. A 2.5 mm hex key, flat up in its hex hole, is modelled as a bar
# 2.5 mm tall with its end edges rounded 0.2 mm, pushed straight in along +X.
# The steel key slides on the PLA latch at a friction coefficient under 0.5
# (PLA on PLA is about 0.3 to 0.5); a push only turns the latch while the
# coefficient stays under the critical value the check reports, which must
# clear 0.5 by 40 percent.
KEY_HALF = 1.25
KEY_TIP_ROUND = 0.2
KEY_PUSH_END = 5.0  # tip position (X) where the push simulation stops, past the latch
FRICTION_MARGIN = 0.70
# Sliding the lid off, the latch's 1 mm chamfered edge may ride over the far
# slot wall; anything deeper than this would meet its vertical face instead.
RIDE_DEPTH_HELD, RIDE_DEPTH_RESTING = 0.40, 0.70
# Marking on the side face the key goes in through: a caution sign (a
# triangle with an exclamation mark left standing in it) under the key hole,
# and a line leading up from its tip to the dimple, sunk MARK_DEPTH. Offsets
# are (Y, Z) from the key hole's centre; read from outside with the box on its
# base, the latch end is on the left and the sign hangs under the hole.
MARK_LINE = (0.4, 2.2, 7.7)  # half width, Z offsets of its ends; the top end runs into the dimple
MARK_SIGN = (8.7, 7.0)  # Z offset of the triangle's tip, side length
MARK_BANG = (0.45, 1.9, 3.9, 4.85, 0.5)  # bar half width, bar ends, dot centre, below the tip; dot radius

# Plug envelopes (thickness along X, width along Y, length along Z, blades
# included) standing on the cavity floor, and the thinnest plug body the slot
# must stop. US NEMA 1-15 and 5-15 plugs: blades 15.9 mm long, 12.7 mm apart.
PLUGS = (
    ("LargePlug", (32.0, 45.0, 62.0)),  # heater or vacuum plug: 45 x 32 x 46 body plus blades
    ("RightAnglePlug", (24.0, 40.0, 46.0)),  # flat right-angle plug, cord leaving the side
)
THINNEST_PLUG_BODY = 9.5  # flat low-profile plug bodies; molded plugs are 15 to 30 mm thick
CORD_D = 8.4  # 16/3 SJT; 18/3 SJT is about 7.4 mm, flat SPT-2 lamp cord about 4 x 8.5 mm

# --------------------------------------------------------------------------
# Sketch helpers (fully constrained sketches)
# --------------------------------------------------------------------------


def named(sk, ci, name, expr):
    if name:
        sk.renameConstraint(ci, name)
        if expr:
            sk.setExpression("Constraints." + name, expr)


def distance_constraint(sk, kind, geo, pos, value, name=None, expr=None):
    """DistanceX/DistanceY of a sketch point from the origin, kept positive."""
    if value >= 0:
        ci = sk.addConstraint(Sketcher.Constraint(kind, -1, 1, geo, pos, value))
        named(sk, ci, name, expr)
    else:
        ci = sk.addConstraint(Sketcher.Constraint(kind, geo, pos, -1, 1, -value))
        named(sk, ci, name, "-(%s)" % expr if expr else None)
    return ci


def polygon(sk, pts, exprs=None, prefix=""):
    """Closed polygon of lines, fully constrained by its vertex coordinates.

    ``exprs`` may give, per vertex, a pair of expressions for its sketch
    coordinates (either may be None); those constraints are named
    ``<prefix>P<i>U`` and ``<prefix>P<i>V``.
    """
    n = len(pts)
    exprs = exprs or [(None, None)] * n
    geo = [sk.addGeometry(Part.LineSegment(V(pts[i][0], pts[i][1], 0),
                                           V(pts[(i + 1) % n][0], pts[(i + 1) % n][1], 0)), False)
           for i in range(n)]
    for i in range(n):
        sk.addConstraint(Sketcher.Constraint("Coincident", geo[i], 2, geo[(i + 1) % n], 1))
    for i in range(n):
        x, y = pts[i]
        ex, ey = exprs[i]
        if abs(x) < 1e-9:
            sk.addConstraint(Sketcher.Constraint("PointOnObject", geo[i], 1, -2))
        else:
            distance_constraint(sk, "DistanceX", geo[i], 1, x, "%sP%dU" % (prefix, i) if ex else None, ex)
        if abs(y) < 1e-9:
            sk.addConstraint(Sketcher.Constraint("PointOnObject", geo[i], 1, -1))
        else:
            distance_constraint(sk, "DistanceY", geo[i], 1, y, "%sP%dV" % (prefix, i) if ey else None, ey)
    return geo


def rounded_rect(sk, x, y, r, exprs=None, prefix=""):
    """Rounded rectangle, fully constrained: side positions and one radius.

    ``exprs`` may hold expressions for "x0", "x1", "y0", "y1" and "r".
    """
    exprs = exprs or {}
    (x0, x1), (y0, y1) = x, y
    lines = [
        ((x0 + r, y0), (x1 - r, y0)),  # bottom
        ((x1, y0 + r), (x1, y1 - r)),  # right
        ((x1 - r, y1), (x0 + r, y1)),  # top
        ((x0, y1 - r), (x0, y0 + r)),  # left
    ]
    corners = [((x1 - r, y0 + r), -90), ((x1 - r, y1 - r), 0), ((x0 + r, y1 - r), 90), ((x0 + r, y0 + r), 180)]
    lg = [sk.addGeometry(Part.LineSegment(V(a[0], a[1], 0), V(b[0], b[1], 0)), False) for a, b in lines]
    ag = []
    for (cx, cy), start in corners:
        arc = Part.ArcOfCircle(Part.Circle(V(cx, cy, 0), V(0, 0, 1), r),
                               math.radians(start), math.radians(start + 90))
        ag.append(sk.addGeometry(arc, False))
    for i in range(4):
        sk.addConstraint(Sketcher.Constraint("Tangent", lg[i], 2, ag[i], 1))
        sk.addConstraint(Sketcher.Constraint("Tangent", ag[i], 2, lg[(i + 1) % 4], 1))
    sk.addConstraint(Sketcher.Constraint("Horizontal", lg[0]))
    sk.addConstraint(Sketcher.Constraint("Horizontal", lg[2]))
    sk.addConstraint(Sketcher.Constraint("Vertical", lg[1]))
    sk.addConstraint(Sketcher.Constraint("Vertical", lg[3]))
    for i in range(1, 4):
        sk.addConstraint(Sketcher.Constraint("Equal", ag[0], ag[i]))
    ci = sk.addConstraint(Sketcher.Constraint("Radius", ag[0], r))
    named(sk, ci, prefix + "R" if exprs.get("r") else None, exprs.get("r"))
    distance_constraint(sk, "DistanceY", lg[0], 1, y0, prefix + "Y0" if exprs.get("y0") else None, exprs.get("y0"))
    distance_constraint(sk, "DistanceY", lg[2], 1, y1, prefix + "Y1" if exprs.get("y1") else None, exprs.get("y1"))
    distance_constraint(sk, "DistanceX", lg[3], 1, x0, prefix + "X0" if exprs.get("x0") else None, exprs.get("x0"))
    distance_constraint(sk, "DistanceX", lg[1], 1, x1, prefix + "X1" if exprs.get("x1") else None, exprs.get("x1"))
    return lg + ag


def circle(sk, cx, cy, r, exprs=None, prefix=""):
    exprs = exprs or {}
    g = sk.addGeometry(Part.Circle(V(cx, cy, 0), V(0, 0, 1), r), False)
    distance_constraint(sk, "DistanceX", g, 3, cx, prefix + "CX" if exprs.get("x") else None, exprs.get("x"))
    distance_constraint(sk, "DistanceY", g, 3, cy, prefix + "CY" if exprs.get("y") else None, exprs.get("y"))
    ci = sk.addConstraint(Sketcher.Constraint("Radius", g, r))
    named(sk, ci, prefix + "R" if exprs.get("r") else None, exprs.get("r"))
    return g


def origin_feature(body, role):
    return [f for f in body.Origin.OriginFeatures if f.Role == role][0]


def sketch(body, name, plane_role, offset=0.0, offset_expr=None):
    """Sketch on a body origin plane, offset along the plane normal."""
    sk = body.newObject("Sketcher::SketchObject", name)
    sk.AttachmentSupport = [(origin_feature(body, plane_role), "")]
    sk.MapMode = "FlatFace"
    sk.AttachmentOffset = App.Placement(V(0, 0, offset), App.Rotation())
    if offset_expr:
        sk.setExpression(".AttachmentOffset.Base.z", offset_expr)
    return sk


def side_face_sketch(body, name, depth, depth_expr):
    """Sketch facing out of the -X side, ``depth`` in from the side face.

    FreeCAD's YZ plane maps sketch (u, v) to global (Y, Z) with its normal
    along +X; turned half a turn about u it maps (u, v) to (Y, -Z) with the
    normal along -X. That is how the side looks from outside with the box
    standing on its base, so text reads correctly, and a pocket cuts into
    the wall (+X).
    """
    expr = "-(Params.OUTER_X - %s)" % depth_expr if depth_expr else "-Params.OUTER_X"
    sk = body.newObject("Sketcher::SketchObject", name)
    sk.AttachmentSupport = [(origin_feature(body, "YZ_Plane"), "")]
    sk.MapMode = "FlatFace"
    sk.AttachmentOffset = App.Placement(V(0, 0, -(P["OUTER_X"] - depth)), App.Rotation(V(1, 0, 0), 180))
    sk.setExpression(".AttachmentOffset.Base.z", expr)
    return sk


def side_uv(y, z):
    """Global (Y, Z) to the side-face sketch's (u, v)."""
    return (y, -z)


def finish_sketch(sk):
    sk.solve()
    if not sk.FullyConstrained:
        raise RuntimeError("sketch %s is not fully constrained" % sk.Name)


def pad(body, sk, name, length_expr, reversed_=False):
    f = body.newObject("PartDesign::Pad", name)
    f.Refine = True
    f.Profile = sk
    f.Type = "Length"
    f.setExpression("Length", length_expr)
    f.Reversed = reversed_
    return f


def pocket(body, sk, name, length_expr=None, reversed_=False, through_symmetric=False):
    f = body.newObject("PartDesign::Pocket", name)
    f.Refine = True
    f.Profile = sk
    if through_symmetric:
        f.Type = "ThroughAll"
        f.Midplane = True
    else:
        f.Type = "Length"
        f.setExpression("Length", length_expr)
    f.Reversed = reversed_
    return f


def loft(body, kind, name, first, second):
    f = body.newObject("PartDesign::%sLoft" % kind, name)
    f.Refine = True
    f.Profile = first
    f.Sections = [second]
    f.Ruled = True
    return f


def recompute(doc, *objs):
    doc.recompute()
    for o in objs:
        if "Invalid" in o.State or "Touched" in o.State:
            raise RuntimeError("%s did not recompute cleanly: %s" % (o.Name, o.State))


def report(label, shape):
    for sh in shape.Shells[1:]:
        sb = sh.BoundBox
        print("    extra shell x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f" % (
            sb.XMin, sb.XMax, sb.YMin, sb.YMax, sb.ZMin, sb.ZMax))
    bb = shape.BoundBox
    print("  %-22s solids %d shells %d valid %s vol %10.1f  z %.2f..%.2f" % (
        label, len(shape.Solids), len(shape.Shells), shape.isValid(), shape.Volume, bb.ZMin, bb.ZMax))


def outline_exprs(prefix, inset_expr=None):
    """Expressions for the housing outline, optionally grown or shrunk."""
    if inset_expr is None:
        return {"x0": "-Params.OUTER_X", "x1": "Params.OUTER_X", "y0": "-Params.OUTER_Y",
                "y1": "Params.OUTER_Y", "r": "Params.OUTER_R"}
    return {"x0": "-(Params.OUTER_X + %s)" % inset_expr, "x1": "Params.OUTER_X + %s" % inset_expr,
            "y0": "-(Params.OUTER_Y + %s)" % inset_expr, "y1": "Params.OUTER_Y + %s" % inset_expr,
            "r": "Params.OUTER_R + %s" % inset_expr}


# --------------------------------------------------------------------------
# Spreadsheet
# --------------------------------------------------------------------------


def build_params(doc):
    sheet = doc.addObject("Spreadsheet::Sheet", "Params")
    sheet.set("A1", "Parameter")
    sheet.set("B1", "Value")
    sheet.set("C1", "Note")
    for row, (name, value, note) in enumerate(PARAMS, start=2):
        sheet.set("A%d" % row, name)
        if isinstance(value, str):
            sheet.set("B%d" % row, value)
        else:
            sheet.set("B%d" % row, "=%g mm" % value)
        sheet.setAlias("B%d" % row, name)
        sheet.set("C%d" % row, note)
    doc.recompute()
    for name, _value, _note in PARAMS:
        got = sheet.get(name)
        got = float(got.Value) if hasattr(got, "Value") else float(got)
        if abs(got - P[name]) > 1e-6:
            raise RuntimeError("spreadsheet %s = %s, expected %s" % (name, got, P[name]))
    return sheet


# --------------------------------------------------------------------------
# Vault body
# --------------------------------------------------------------------------


def build_interface(doc):
    solid = Part.read(str(BOTTOM_SOURCE))
    if len(solid.Solids) != 1:
        raise RuntimeError("expected one solid in %s (is it an LFS pointer?)" % BOTTOM_SOURCE)
    imp = doc.addObject("Part::Feature", "BottomHousingImport")
    imp.Label = "bottom-housing.step (Onshape export)"
    imp.Shape = solid.Solids[0]
    imp.Visibility = False
    keep = doc.addObject("Part::Box", "InterfaceCut")
    keep.Label = "Keep above CUT_Z"
    keep.Length, keep.Width, keep.Height = 100, 160, 40
    keep.Placement.Base = V(-50, -80, 0)
    keep.setExpression("Height", "Params.CUT_Z")
    keep.Visibility = False
    common = doc.addObject("Part::Common", "Interface")
    common.Label = "Bottom housing interface (above CUT_Z)"
    common.Base = imp
    common.Tool = keep
    common.Refine = True
    common.Visibility = False
    recompute(doc, common)
    report("interface", common.Shape)
    return imp, common

def build_part(doc, interface):
    print("plug lockout")
    body = doc.addObject("PartDesign::Body", "PlugLockout")
    body.BaseFeature = interface
    recompute(doc, body)

    # Outer wall: the housing outline from the cut plane down to the base.
    sk = sketch(body, "OuterSketch", "XY_Plane", P["CUT_Z"], "Params.CUT_Z")
    rounded_rect(sk, (-P["OUTER_X"], P["OUTER_X"]), (-P["OUTER_Y"], P["OUTER_Y"]), P["OUTER_R"],
                 outline_exprs("O"), "Outer")
    finish_sketch(sk)
    outer = pad(body, sk, "OuterWall", "Params.BASE_Z - Params.CUT_Z")
    recompute(doc, sk, outer)
    report("OuterWall", body.Shape)

    # Fill the two features the original opened through its underside: the
    # back magnet bore (pressed in from below) and the stand clip slot. Below
    # the cut they would be sealed voids.
    sk = sketch(body, "FillMagnetBoreSketch", "XY_Plane", OLD_MAG_HOLE["z0"])
    circle(sk, P["MAG_X"], P["MAG_Y"], OLD_MAG_HOLE["r"], {"x": "Params.MAG_X", "y": "Params.MAG_Y"}, "Bore")
    finish_sketch(sk)
    f1 = pad(body, sk, "FillMagnetBore", "Params.CUT_Z - %g mm" % OLD_MAG_HOLE["z0"])
    recompute(doc, sk, f1)
    sx, sy = OLD_STAND_SLOT["x"], OLD_STAND_SLOT["y"]
    sk = sketch(body, "FillStandSlotSketch", "XY_Plane", OLD_STAND_SLOT["z0"])
    polygon(sk, [(sx[0], sy[0]), (sx[1], sy[0]), (sx[1], sy[1]), (sx[0], sy[1])])
    finish_sketch(sk)
    f2 = pad(body, sk, "FillStandSlot", "Params.CUT_Z - %g mm" % OLD_STAND_SLOT["z0"])
    recompute(doc, sk, f2)

    # Back magnet, now pressed in from the top like the front magnet.
    sk = sketch(body, "BackMagnetSketch", "XY_Plane", P["TOP_FACE_Z"] - 1.0, "Params.TOP_FACE_Z - 1 mm")
    circle(sk, P["MAG_X"], P["MAG_Y"], P["MAG_R"],
           {"x": "Params.MAG_X", "y": "Params.MAG_Y", "r": "Params.MAG_R"}, "Magnet")
    finish_sketch(sk)
    mag = pocket(body, sk, "BackMagnetPocket", "Params.MAG_FLOOR_Z - Params.TOP_FACE_Z + 1 mm", reversed_=True)
    recompute(doc, sk, mag)
    report("Fills + magnet", body.Shape)

    # Opening through the interface, where the key tray was.
    open_exprs = {"x0": "-Params.OPEN_X", "x1": "Params.OPEN_X", "y0": "Params.OPEN_Y0",
                  "y1": "Params.OPEN_Y1", "r": "Params.OPEN_R"}
    sk = sketch(body, "OpeningSketch", "XY_Plane", P["TOP_FACE_Z"] - 1.0, "Params.TOP_FACE_Z - 1 mm")
    rounded_rect(sk, (-P["OPEN_X"], P["OPEN_X"]), (P["OPEN_Y0"], P["OPEN_Y1"]), P["OPEN_R"], open_exprs, "Open")
    finish_sketch(sk)
    opening = pocket(body, sk, "Opening", "Params.CUT_Z - Params.TOP_FACE_Z + 1 mm", reversed_=True)
    recompute(doc, sk, opening)

    # Transition from the opening out to the thin walls: no face is flatter
    # than 45 degrees, so the ceiling prints without support.
    sk_a = sketch(body, "TransitionTop", "XY_Plane", P["CUT_Z"], "Params.CUT_Z")
    rounded_rect(sk_a, (-P["OPEN_X"], P["OPEN_X"]), (P["OPEN_Y0"], P["OPEN_Y1"]), P["OPEN_R"], open_exprs, "Open")
    finish_sketch(sk_a)
    inner_exprs = {"x0": "-Params.INNER_X", "x1": "Params.INNER_X", "y0": "-Params.INNER_Y",
                   "y1": "Params.INNER_Y", "r": "Params.INNER_R"}
    sk_b = sketch(body, "TransitionBottom", "XY_Plane", P["TRANSITION_Z"], "Params.TRANSITION_Z")
    rounded_rect(sk_b, (-P["INNER_X"], P["INNER_X"]), (-P["INNER_Y"], P["INNER_Y"]), P["INNER_R"],
                 inner_exprs, "Inner")
    finish_sketch(sk_b)
    trans = loft(body, "Subtractive", "Transition", sk_a, sk_b)
    recompute(doc, sk_a, sk_b, trans)

    sk = sketch(body, "CavitySketch", "XY_Plane", P["TRANSITION_Z"], "Params.TRANSITION_Z")
    rounded_rect(sk, (-P["INNER_X"], P["INNER_X"]), (-P["INNER_Y"], P["INNER_Y"]), P["INNER_R"],
                 inner_exprs, "Inner")
    finish_sketch(sk)
    cavity = pocket(body, sk, "Cavity", "Params.FLOOR_Z - Params.TRANSITION_Z", reversed_=True)
    recompute(doc, sk, cavity)
    report("Cavity", body.Shape)

    # Cord slot: a vertical slot through the magnet-end wall, open at the
    # slide channel floor so the cord drops in while the plug drops into the
    # cavity, with a rounded end level with the cavity floor. The top housing
    # closes its upper end when it is on. It is cut only between SLOT_Y0 and
    # SLOT_Y1, so the latch end wall stays whole.
    sk = sketch(body, "CordSlotSketch", "XZ_Plane")
    rot = sk.Placement.Rotation
    ux = rot.multVec(V(1, 0, 0)).x  # sketch u along global X: +1 or -1
    vz = rot.multVec(V(0, 1, 0)).z  # sketch v along global Z: +1 or -1
    ny = rot.multVec(V(0, 0, 1)).y  # sketch normal along global Y: +1 or -1
    if abs(abs(ux) - 1) > 1e-9 or abs(abs(vz) - 1) > 1e-9 or abs(abs(ny) - 1) > 1e-9:
        raise RuntimeError("unexpected XZ_Plane orientation")
    mid_y = (P["SLOT_Y0"] + P["SLOT_Y1"]) / 2
    sk.AttachmentOffset = App.Placement(V(0, 0, mid_y * ny), App.Rotation())
    sk.setExpression(".AttachmentOffset.Base.z", "%s(Params.SLOT_Y0 + Params.SLOT_Y1) / 2" % ("" if ny > 0 else "-"))
    r, cx = P["SLOT_R"], P["SLOT_X"] * ux
    zt, ze = P["SLOT_TOP_Z"] * vz, P["SLOT_END_Z"] * vz
    xl, xr = cx - r, cx + r
    top = sk.addGeometry(Part.LineSegment(V(xl, zt, 0), V(xr, zt, 0)), False)
    right = sk.addGeometry(Part.LineSegment(V(xr, zt, 0), V(xr, ze, 0)), False)
    left = sk.addGeometry(Part.LineSegment(V(xl, ze, 0), V(xl, zt, 0)), False)
    # The rounded end lies on the far side of ze from zt.
    a0, a1 = (math.pi, 2 * math.pi) if ze < zt else (0.0, math.pi)
    arc = sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(cx, ze, 0), V(0, 0, 1), r), a0, a1), False)
    sk.addConstraint(Sketcher.Constraint("Coincident", top, 2, right, 1))
    sk.addConstraint(Sketcher.Constraint("Coincident", left, 2, top, 1))
    # Arc start is at angle a0, end at a1.
    p_a0 = V(cx + r * math.cos(a0), ze + r * math.sin(a0), 0)
    if (p_a0 - V(xr, ze, 0)).Length < 1e-6:
        sk.addConstraint(Sketcher.Constraint("Tangent", right, 2, arc, 1))
        sk.addConstraint(Sketcher.Constraint("Tangent", arc, 2, left, 1))
    else:
        sk.addConstraint(Sketcher.Constraint("Tangent", left, 1, arc, 1))
        sk.addConstraint(Sketcher.Constraint("Tangent", arc, 2, right, 2))
    sk.addConstraint(Sketcher.Constraint("Horizontal", top))
    sk.addConstraint(Sketcher.Constraint("Vertical", right))
    sk.addConstraint(Sketcher.Constraint("Vertical", left))
    ci = sk.addConstraint(Sketcher.Constraint("Radius", arc, r))
    named(sk, ci, "SlotR", "Params.SLOT_R")
    sgn_x = "" if ux > 0 else "-"
    sgn_z = "" if vz > 0 else "-"
    distance_constraint(sk, "DistanceX", arc, 3, cx, "SlotX", "%sParams.SLOT_X" % sgn_x if cx != 0 else None)
    distance_constraint(sk, "DistanceY", arc, 3, ze, "SlotEndZ", "%sParams.SLOT_END_Z" % sgn_z)
    distance_constraint(sk, "DistanceY", top, 1, zt, "SlotTopZ", "%sParams.SLOT_TOP_Z" % sgn_z)
    finish_sketch(sk)
    slot = body.newObject("PartDesign::Pocket", "CordSlot")
    slot.Refine = True
    slot.Profile = sk
    slot.Type = "Length"
    slot.Midplane = True
    slot.setExpression("Length", "Params.SLOT_Y1 - Params.SLOT_Y0")
    recompute(doc, sk, slot)
    report("CordSlot", body.Shape)
    build_key_hole(doc, body)
    return body


def key_hole_outline():
    """The hex key hole in global (Y, Z), flats top and bottom, with
    expressions for the side-face sketch."""
    y, z, a = P["KEY_Y"], P["KEY_Z"], P["KEY_AF"] / 2
    c = a * 2 / math.sqrt(3)
    pts = [(y - c, z), (y - c / 2, z - a), (y + c / 2, z - a), (y + c, z), (y + c / 2, z + a), (y - c / 2, z + a)]
    yc, yh, zs = "Params.KEY_AF / sqrt(3)", "Params.KEY_AF / (2 * sqrt(3))", "Params.KEY_AF / 2"
    ex = [("Params.KEY_Y - %s" % yc, "-Params.KEY_Z"), ("Params.KEY_Y - %s" % yh, "-(Params.KEY_Z - %s)" % zs),
          ("Params.KEY_Y + %s" % yh, "-(Params.KEY_Z - %s)" % zs), ("Params.KEY_Y + %s" % yc, "-Params.KEY_Z"),
          ("Params.KEY_Y + %s" % yh, "-(Params.KEY_Z + %s)" % zs), ("Params.KEY_Y - %s" % yh, "-(Params.KEY_Z + %s)" % zs)]
    return pts, ex


def dimple_floor_r():
    """Radius of the dimple's floor: just clear of the key hole's corners."""
    return P["KEY_AF"] / math.sqrt(3) + 0.1


DIMPLE_FLOOR_EXPR = "(Params.KEY_AF / sqrt(3) + 0.1 mm)"


def mark_outlines():
    """The line, the sign's triangle and its exclamation bar in global (Y, Z),
    with expressions that keep them on the key hole, and the dot (centre,
    radius)."""
    hw, z0, z1 = MARK_LINE
    tip, side = MARK_SIGN
    h = side * math.sqrt(3) / 2
    bw, b0, b1, dot_z, dot_r = MARK_BANG
    shapes = (("Line", [(-hw, z0), (hw, z0), (hw, z1), (-hw, z1)]),
              ("Sign", [(0.0, tip), (side / 2, tip + h), (-side / 2, tip + h)]),
              ("Bar", [(-bw, tip + b0), (bw, tip + b0), (bw, tip + b1), (-bw, tip + b1)]))
    out = []
    for name, pts in shapes:
        out.append((name, [(P["KEY_Y"] + du, P["KEY_Z"] + dz) for du, dz in pts],
                    [("Params.KEY_Y + (%g mm)" % du, "-(Params.KEY_Z + (%g mm))" % dz) for du, dz in pts]))
    return out, ((P["KEY_Y"], P["KEY_Z"] + tip + dot_z), dot_r, tip + dot_z)


def mark_bottom():
    """Z offset of the sign's base below the key hole's centre."""
    return MARK_SIGN[0] + MARK_SIGN[1] * math.sqrt(3) / 2


def build_key_hole(doc, body):
    """Emergency bypass: the dimple, the key hole behind its skin, and the marking."""
    # Dimple: a shallow cone over the hole, so the spot shows and the key's
    # end finds the hole. Its walls are 51 degrees from the hole's axis, so
    # the upper one prints 39 degrees from vertical. The cut starts 0.2 mm
    # outside the face.
    slope = "(Params.KEY_DIMPLE_R - %s) / Params.KEY_DIMPLE_DEPTH" % DIMPLE_FLOOR_EXPR
    r_out = P["KEY_DIMPLE_R"] + 0.2 * (P["KEY_DIMPLE_R"] - dimple_floor_r()) / P["KEY_DIMPLE_DEPTH"]
    centre = {"x": "Params.KEY_Y", "y": "-Params.KEY_Z"}
    sk_a = side_face_sketch(body, "KeyDimpleOuterSketch", -0.2, "(-0.2 mm)")
    circle(sk_a, *side_uv(P["KEY_Y"], P["KEY_Z"]), r_out, dict(centre, r="Params.KEY_DIMPLE_R + 0.2 mm * " + slope), "Dimple")
    finish_sketch(sk_a)
    sk_b = side_face_sketch(body, "KeyDimpleFloorSketch", P["KEY_DIMPLE_DEPTH"], "Params.KEY_DIMPLE_DEPTH")
    circle(sk_b, *side_uv(P["KEY_Y"], P["KEY_Z"]), dimple_floor_r(), dict(centre, r=DIMPLE_FLOOR_EXPR), "Floor")
    finish_sketch(sk_b)
    f = loft(body, "Subtractive", "KeyDimple", sk_a, sk_b)
    recompute(doc, sk_a, sk_b, f)

    # The hole runs straight in from behind the skin at the dimple's floor,
    # through the side wall beside the latch's free edge, into the latch slot.
    sk = side_face_sketch(body, "KeyHoleSketch", P["KEY_DIMPLE_DEPTH"] + P["KEY_SKIN"],
                          "(Params.KEY_DIMPLE_DEPTH + Params.KEY_SKIN)")
    pts, exprs = key_hole_outline()
    polygon(sk, [side_uv(y, z) for y, z in pts], exprs, "Key")
    finish_sketch(sk)
    f = pocket(body, sk, "KeyHole",
               "Params.OUTER_X - Params.KEY_DIMPLE_DEPTH - Params.KEY_SKIN + Params.LATCH_SLOT_X0 + 0.5 mm")
    recompute(doc, sk, f)
    report("Key hole", body.Shape)

    # Marking, sunk into the side face: a caution sign under the hole, its
    # exclamation mark left standing, and a line from its tip up to the
    # dimple.
    sk = side_face_sketch(body, "BypassMarkSketch", 0.0, None)
    flat = P["OUTER_Y"] - P["OUTER_R"] - 0.5
    shapes, (dot, dot_r, dot_dz) = mark_outlines()
    for name, pts, exprs in shapes:
        if any(abs(y) > flat for y, _ in pts):
            raise RuntimeError("the bypass %s runs off the flat side face" % name.lower())
        polygon(sk, [side_uv(y, z) for y, z in pts], exprs, name)
    circle(sk, *side_uv(*dot), dot_r, {"x": "Params.KEY_Y", "y": "-(Params.KEY_Z + (%g mm))" % dot_dz}, "Dot")
    finish_sketch(sk)
    f = pocket(body, sk, "BypassMark", "Params.MARK_DEPTH")
    recompute(doc, sk, f)
    report("Bypass marking", body.Shape)


def hex_prism(zc, af, x0, x1):
    """Hex prism along X at KEY_Y, centred on depth ``zc``, flats top and bottom."""
    a = af / 2
    c = a * 2 / math.sqrt(3)
    y = P["KEY_Y"]
    pts = [(y - c, zc), (y - c / 2, zc - a), (y + c / 2, zc - a), (y + c, zc), (y + c / 2, zc + a), (y - c / 2, zc + a)]
    ring = [V(x0, py, pz) for py, pz in pts]
    return Part.Face(Part.makePolygon(ring + [ring[0]])).extrude(V(x1 - x0, 0, 0))


def key_hole_solid(x0=None, x1=None):
    """The key hole as a solid, by default from behind the skin into the latch slot."""
    x0 = -P["OUTER_X"] + P["KEY_DIMPLE_DEPTH"] + P["KEY_SKIN"] if x0 is None else x0
    x1 = P["LATCH_SLOT_X0"] + 0.5 if x1 is None else x1
    return hex_prism(P["KEY_Z"], P["KEY_AF"], x0, x1)


def dimple_solid(grow=0.0):
    """The dimple over the key hole as a cone, from 0.2 mm outside the face to its floor."""
    r_out = P["KEY_DIMPLE_R"] + 0.2 * (P["KEY_DIMPLE_R"] - dimple_floor_r()) / P["KEY_DIMPLE_DEPTH"]
    return Part.makeCone(r_out + grow, dimple_floor_r() + grow, P["KEY_DIMPLE_DEPTH"] + 0.2,
                         V(-P["OUTER_X"] - 0.2, P["KEY_Y"], P["KEY_Z"]), V(1, 0, 0))


def latch_profile(latch):
    """Outline (x, z) of the latch's uniform section, resampled every 0.05 mm,
    and the pivot fitted to its shaft bore."""
    loops = [np.array([(p.x, p.z) for p in w.discretize(Deflection=0.01)]) for w in latch.slice(V(0, 1, 0), LATCH_SECTION_Y)]

    def area(q):
        return 0.5 * abs(np.dot(q[:, 0], np.roll(q[:, 1], 1)) - np.dot(q[:, 1], np.roll(q[:, 0], 1)))
    loops.sort(key=area)
    outline, bore = loops[-1], loops[0]
    cx, cz = bore.mean(axis=0)
    for _ in range(50):  # least-squares circle, leaving out the shaft's D flat
        keep = np.hypot(bore[:, 0] - cx, bore[:, 1] - cz) > np.median(np.hypot(bore[:, 0] - cx, bore[:, 1] - cz)) - 0.05
        a = np.c_[2 * bore[keep], np.ones(keep.sum())]
        cx, cz = np.linalg.lstsq(a, (bore[keep] ** 2).sum(1), rcond=None)[0][:2]
    dense = []
    for p, q in zip(outline, np.roll(outline, -1, axis=0)):
        n = max(1, int(math.ceil(np.hypot(*(q - p)) / 0.05)))
        dense += [p + (q - p) * k / n for k in range(n)]
    return np.array(dense), np.array([cx, cz])


def turn_profile(pts, piv, a):
    """Turn (x, z) points about the pivot; positive angles move the tip toward +X."""
    c, s = math.cos(math.radians(a)), math.sin(math.radians(a))
    d = pts - piv
    return np.c_[piv[0] + c * d[:, 0] + s * d[:, 1], piv[1] - s * d[:, 0] + c * d[:, 1]]


def key_gap(pts, tip, zc):
    """Clearance from the key's end to the nearest latch point, that point,
    and the push direction there.

    The key is a bar along X ending at ``tip``, KEY_HALF either side of
    ``zc``, with its end edges rounded KEY_TIP_ROUND (a rounded box's
    signed distance, taken over the densely resampled latch outline).
    """
    rc = KEY_TIP_ROUND
    centre = np.array([tip - 50.0, zc])
    half = np.array([50.0 - rc, KEY_HALF - rc])
    d = pts - centre
    q = np.abs(d) - half
    outside = np.hypot(np.maximum(q[:, 0], 0), np.maximum(q[:, 1], 0))
    sdf = outside + np.minimum(np.maximum(q[:, 0], q[:, 1]), 0.0) - rc
    i = int(np.argmin(sdf))
    if outside[i] > 0:
        n = np.maximum(q[i], 0) * np.sign(d[i])
    else:
        n = np.array([np.sign(d[i, 0]), 0.0]) if q[i, 0] > q[i, 1] else np.array([0.0, np.sign(d[i, 1])])
    return sdf[i], pts[i], n / np.linalg.norm(n)


def critical_friction(q, n, piv, d):
    """Friction coefficient above which the push at this contact jams.

    ``q`` is the contact on the latch, ``n`` the push direction there and
    ``d`` the key's direction of travel. The contact force is the push plus
    friction against the latch sliding over the key; it turns the latch out
    of the slot while its torque about the pivot is positive.
    """
    arm = q - piv

    def torque(f):
        return arm[1] * f[0] - arm[0] * f[1]
    t = np.array([-n[1], n[0]])
    v_latch = np.array([arm[1], -arm[0]])  # velocity of the contact per unit turn
    w = (d @ n) / (v_latch @ n)
    slip = (w * v_latch - d) @ t
    t_push, t_fric = torque(n), torque(-np.sign(slip) * t)
    if t_push <= 0:
        return 0.0
    return t_push / -t_fric if t_fric < 0 else math.inf


def push_latch(outline, piv, zc, step=0.05):
    """Push the key straight in at depth ``zc`` and turn the latch just enough
    to make room for it at every step.

    Returns the angle the latch ends at, the lowest critical friction over
    the pushing contacts, and whether the key jammed (only a backward turn,
    which the slot wall stops, would make room).
    """
    a, mu = 0.0, math.inf
    d = np.array([1.0, 0.0])
    for i in range(int((KEY_PUSH_END - P["LATCH_SLOT_X0"]) / step) + 1):
        tip = P["LATCH_SLOT_X0"] + i * step
        if key_gap(turn_profile(outline, piv, a), tip, zc)[0] >= 0:
            continue
        lo, hi = a, a + 0.5
        while key_gap(turn_profile(outline, piv, hi), tip, zc)[0] < 0:
            lo, hi = hi, hi + 0.5
            if hi > 90:
                return a, mu, True
        for _ in range(30):
            m = (lo + hi) / 2
            if key_gap(turn_profile(outline, piv, m), tip, zc)[0] < 0:
                lo = m
            else:
                hi = m
        a = hi
        _, q, n = key_gap(turn_profile(outline, piv, a + 0.02), tip, zc)
        mu = min(mu, critical_friction(q, n, piv, d))
    return a, mu, False


def key_heights():
    """Key centre depth held up against the top of its hole, and resting on the bottom."""
    play = P["KEY_AF"] / 2 - KEY_HALF
    return {"held up": P["KEY_Z"] - play, "resting": P["KEY_Z"] + play}


def assembly_parts():
    """Top housing, latch and screen from the assembly, in the housing frame."""
    doc = App.newDocument("asm")
    Import.insert(str(ASSEMBLY), doc.Name)
    place = App.Placement(V(20.35, 49.12, -1.56), App.Rotation(V(0, 1, 0), 180))
    parts = {}
    for o in doc.Objects:
        if o.TypeId == "Part::Feature" and o.Shape.Solids:
            parts[o.Label] = o.Shape.transformGeometry(place.toMatrix())
    App.closeDocument(doc.Name)
    return parts

def build_references(doc):
    """Plug envelopes standing on the cavity floor and the cord in its slot."""
    grp = doc.addObject("App::DocumentObjectGroup", "References")
    floor = P["FLOOR_Z"]
    refs = []
    for name, (thick, width, length) in PLUGS:
        o = doc.addObject("Part::Feature", name)
        o.Shape = Part.makeBox(thick, width, length, V(-thick / 2, -width / 2, floor - length))
        o.Label = "%s %gx%gx%g mm" % (name, thick, width, length)
        grp.addObject(o)
        refs.append(o)
    cord = doc.addObject("Part::Feature", "Cord")
    cord.Shape = Part.makeCylinder(CORD_D / 2, 40, V(P["SLOT_X"], P["OUTER_Y"] - 20, P["SLOT_END_Z"] - 0.05), V(0, 1, 0))
    cord.Label = "Cord %g mm" % CORD_D
    grp.addObject(cord)
    refs.append(cord)
    return refs


def check_key(part_shape, parts, fails):
    """The key hole: passage, push on the latch, and the lid sliding off."""
    latch = parts["Locking Latch"]
    outline, piv = latch_profile(latch)
    print("  latch pivot fitted to its shaft bore: X %.2f Z %.2f" % tuple(piv))

    # The key's way in, behind the skin and on past the latch, must be clear
    # of the part and of every part but the latch at both heights. The bar
    # is 0.02 mm under size, so a key touching the hole is not a collision.
    x0, x1 = -P["OUTER_X"] + P["KEY_DIMPLE_DEPTH"] + P["KEY_SKIN"] + 0.01, KEY_PUSH_END
    region = Part.makeBox(x1 - x0 + 2, 8, 8, V(x0 - 1, P["KEY_Y"] - 4, 26))
    part_near = part_shape.common(region)
    others = {k: v.common(region) for k, v in parts.items()
              if k not in ("Locking Latch", "Housing` Bottom") and v.BoundBox.intersect(region.BoundBox)}
    results = {}
    for name, zc in key_heights().items():
        bar = hex_prism(zc, 2 * KEY_HALF - 0.04, x0, x1)
        hit = bar.common(part_near).Volume + sum(bar.common(o).Volume for o in others.values() if o.Volume)
        a, mu, jammed = push_latch(outline, piv, zc)
        results[name] = a
        print("  key %-8s (top at Z %.2f): passage collides %.3f mm^3; latch turned %.1f deg, %s, "
              "lowest critical friction %.2f" % (name, zc - KEY_HALF, hit, a, "JAMS" if jammed else "free", mu))
        if hit > 0.01:
            fails.append("the key's way in (%s) is blocked" % name)
        if jammed or mu < FRICTION_MARGIN:
            fails.append("the key push (%s) jams at friction %.2f" % (name, mu))

    # Sliding the lid off (+Y), the turned latch must pass over the far slot
    # wall, riding its chamfered edge where it still dips below the wall top.
    near = part_shape.common(Part.makeBox(30, 20, 15, V(-25, -50, 26)))
    axis = V(piv[0], 0, piv[1])

    def ride_depth(a):
        deepest = 0.0
        for dy in (0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 7.0):
            turned = latch.copy()
            turned.rotate(axis, V(0, 1, 0), a)
            turned.translate(V(0, dy, 0))
            c = turned.common(near)
            if c.Volume > 1e-5:
                deepest = max(deepest, c.optimalBoundingBox().ZLength)
        return deepest
    free = next((t / 2.0 for t in range(70, 90) if ride_depth(t / 2.0) == 0.0), None)
    print("  the lid slides off with no contact once the latch is turned %s deg" % free)
    for name, limit in (("held up", RIDE_DEPTH_HELD), ("resting", RIDE_DEPTH_RESTING)):
        depth = ride_depth(results[name])
        print("  key %-8s: latch at %.1f deg dips %.2f mm below the far wall top (rides over up to %.2f)" % (
            name, results[name], depth, limit))
        if depth > limit:
            fails.append("with the key %s the latch dips %.2f mm into the far slot wall" % (name, depth))


def check(part_shape, interface_shape, bottom_shape, refs):
    print("checks")
    fails = []
    if len(part_shape.Solids) != 1 or len(part_shape.Shells) != 1 or not part_shape.isValid():
        fails.append("part is not one valid solid with one shell (sealed void?)")

    # Above the cut the part must be the original, minus the opening, the new
    # magnet pocket, the cord slot, the key hole, its dimple and the marking,
    # plus the two fills; nothing else may change.
    above = Part.makeBox(100, 160, P["CUT_Z"] - 20, V(-50, -80, 20))
    orig_above = bottom_shape.common(above)
    removed = orig_above.cut(part_shape)
    opening = Part.makeBox(2 * P["OPEN_X"], P["OPEN_Y1"] - P["OPEN_Y0"], 30,
                           V(-P["OPEN_X"], P["OPEN_Y0"], P["CUT_Z"] - 30))
    magnet = Part.makeCylinder(P["MAG_R"] + 0.01, 30, V(P["MAG_X"], P["MAG_Y"], P["MAG_FLOOR_Z"] - 30))
    slot = Part.makeBox(P["SLOT_W"] + 0.02, P["SLOT_Y1"] - P["SLOT_Y0"], 30,
                        V(P["SLOT_X"] - P["SLOT_R"] - 0.01, P["SLOT_Y0"], P["CUT_Z"] - 30))
    hole = key_hole_solid()
    marking = Part.makeBox(P["MARK_DEPTH"] + 0.02, 2 * P["OUTER_Y"], 30, V(-P["OUTER_X"] - 0.01, -P["OUTER_Y"], 32))
    slot_removed = removed.common(slot).Volume
    unexplained = removed.cut(opening).cut(magnet).cut(slot).cut(hole).cut(dimple_solid(0.01)).cut(marking).Volume
    added = part_shape.common(above).cut(bottom_shape).Volume
    fills = (math.pi * OLD_MAG_HOLE["r"] ** 2 * (P["CUT_Z"] - OLD_MAG_HOLE["z0"])
             + (OLD_STAND_SLOT["x"][1] - OLD_STAND_SLOT["x"][0]) * (OLD_STAND_SLOT["y"][1] - OLD_STAND_SLOT["y"][0])
             * (P["CUT_Z"] - OLD_STAND_SLOT["z0"]))
    print("  above CUT_Z: slot removed %.1f mm^3, removed outside opening/magnet/slot/key hole/dimple/marking "
          "%.3f mm^3, added %.1f mm^3 (fills at most %.1f)" % (slot_removed, unexplained, added, fills))
    if unexplained > 0.05 or added > fills:
        fails.append("the interface above CUT_Z changed")
    if slot_removed < 1.0:
        fails.append("the cord slot does not cut the end wall")
    cut = removed.common(hole).Volume
    run = P["LATCH_SLOT_X0"] + P["OUTER_X"] - P["KEY_DIMPLE_DEPTH"] - P["KEY_SKIN"]
    full = math.sqrt(3) / 2 * P["KEY_AF"] ** 2 * run
    print("  key hole removes %.1f mm^3 of the side wall (%.1f for the full %.2f mm run)" % (cut, full, run))
    if cut < 0.95 * full:
        fails.append("the key hole does not go through the side wall")
    dimple = removed.common(dimple_solid()).Volume
    print("  dimple %.1f mm across and %.2f deep removes %.1f mm^3" % (2 * P["KEY_DIMPLE_R"], P["KEY_DIMPLE_DEPTH"], dimple))
    skin_x = -P["OUTER_X"] + P["KEY_DIMPLE_DEPTH"]
    skin_box = key_hole_solid(skin_x, skin_x + P["KEY_SKIN"])
    skin = part_shape.common(skin_box).Volume
    print("  skin over the key hole %.2f mm^3 of %.2f (%.2f mm thick, at the dimple's floor)" % (
        skin, skin_box.Volume, P["KEY_SKIN"]))
    if skin < 0.99 * skin_box.Volume:
        fails.append("the skin over the key hole is incomplete")
    print("  key hole ceiling bridges %.2f mm (its top flat)" % (P["KEY_AF"] / math.sqrt(3)))

    # The slot must be a through cut at the magnet end only: there is a gap in
    # the wall at the slot and none at the latch end.
    for y, want_open in ((P["OUTER_Y"] - 0.5, True), (-P["OUTER_Y"] + 0.5, False)):
        probe = Part.makeCylinder(1.0, P["FLOOR_Z"] - P["CUT_Z"] - 2, V(P["SLOT_X"], y, P["CUT_Z"] + 1))
        hit = probe.common(part_shape).Volume
        if (hit < 1e-6) != want_open:
            fails.append("end wall at Y %.1f is %s" % (y, "closed" if hit > 1e-6 else "open"))

    parts = assembly_parts()
    for label in ("Housing` Top", "Locking Latch", "PCB Cover"):
        shape = parts[label]
        new = shape.common(part_shape).Volume
        old = shape.common(bottom_shape).Volume
        print("  overlap with %-14s part %.3f  original %.3f" % (label, new, old))
        if new > old + 0.05:
            fails.append("%s overlaps the part more than the original" % label)
    check_key(part_shape, parts, fails)

    for r in refs:
        hit = r.Shape.common(part_shape).Volume
        print("  %-24s overlap %.3f" % (r.Name, hit))
        if hit > 1e-6:
            fails.append("%s does not fit" % r.Name)
    opening = (2 * P["OPEN_X"], P["OPEN_Y1"] - P["OPEN_Y0"])
    for name, (thick, width, _length) in PLUGS:
        if not (thick < opening[0] and width < opening[1]):
            fails.append("%s does not pass the %gx%g opening" % (name, *opening))
    if not (CORD_D < P["SLOT_W"] < THINNEST_PLUG_BODY):
        fails.append("slot width %.2f is not between the cord %.2f and the thinnest plug %.2f" % (
            P["SLOT_W"], CORD_D, THINNEST_PLUG_BODY))

    bb = part_shape.BoundBox
    print("  height %.2f mm, footprint %.1f x %.1f mm" % (bb.ZLength, bb.XLength, bb.YLength))

    # Overhangs in print orientation (bed = BASE_Z, up = -Z): a facet below
    # the cut whose normal points more than 45 degrees toward the bed. The
    # marking's 0.4 mm deep ceilings in the side face are short bridges and
    # are reported apart.
    mesh = MeshPart.meshFromShape(Shape=part_shape, LinearDeflection=0.05, AngularDeflection=0.2, Relative=False)
    bad = mark = 0.0
    bad_at = []
    for f in mesh.Facets:
        nz_print = -f.Normal.z
        xc, yc, zc = (sum(p[i] for p in f.Points) / 3 for i in range(3))
        if zc > P["CUT_Z"] + 0.01 and zc < P["BASE_Z"] - 0.01 and nz_print < -math.cos(math.radians(45)) - 1e-3:
            if xc < -P["OUTER_X"] + P["MARK_DEPTH"] + 0.02 and zc < P["KEY_Z"] + mark_bottom() + 0.5:
                mark += f.Area
            else:
                bad += f.Area
                bad_at.append((round(f.Points[0][0]), round(f.Points[0][1]), round(zc, 1), round(nz_print, 2)))
    print("  bridges: side-face marking %.2f mm^2" % mark)
    print("  overhang area below the cut steeper than 45 deg: %.2f mm^2" % bad)
    for spot in sorted(set(bad_at))[:20]:
        print("    overhang facet at", spot)
    if bad > 0.5:
        fails.append("overhangs below the cut")
    if fails:
        raise RuntimeError("; ".join(fails))


def export_stl(shape, path):
    mesh = MeshPart.meshFromShape(Shape=shape, LinearDeflection=STL_LINEAR_DEFLECTION,
                                  AngularDeflection=STL_ANGULAR_DEFLECTION, Relative=False)
    mesh.write(str(path))

def main():
    for src in (BOTTOM_SOURCE, TOP_SOURCE, ASSEMBLY):
        if src.stat().st_size < 1000:
            raise RuntimeError("%s is an LFS pointer; set LKBX_CAD_DIR to real STEP files" % src)
    doc = App.newDocument("PlugLockout")
    build_params(doc)
    imp, interface = build_interface(doc)
    part = build_part(doc, interface)
    refs = build_references(doc)
    doc.recompute()
    check(part.Shape, interface.Shape, imp.Shape, refs)
    doc.saveAs(str(DOC_OUT))
    part.Shape.exportStep(str(PART_OUT))
    # Print orientation: base on the bed. Rotate 180 degrees about X so the
    # part keeps its handedness, then drop the base onto Z = 0.
    printed = part.Shape.copy()
    printed.rotate(V(0, 0, 0), V(1, 0, 0), 180)
    printed.translate(V(0, 0, -printed.BoundBox.ZMin))
    export_stl(printed, PART_STL)
    for out in (DOC_OUT, PART_OUT, PART_STL):
        print("wrote", out, out.stat().st_size)


main()
