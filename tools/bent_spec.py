"""bent_spec.py - Karaokez's BENT page: what goes on its board (drawn by tools/bent_board.py, the family's shared board; this
file only says what is on this plugin's board).

The board is the echo box's insides: the echo chip, its memory, the clock resistor and the supply. The bends:
  PIN     the clock pin shorts in bursts     STARVE  the clock is starved and wanders
  ADDRESS a line of the memory sticks        REF     the reference voltage sags
  LATCH   the chip locks and restarts        HUM     the supply hums into the comparator
  BEND    the toggle that switches all of it in
Matte black solder mask, red and white print, a hedgehog with a microphone in the copper, REV GC-203.

Q-Links in COLUMNS; bent_board.py stays byte-identical to the family's master (layout registered at run time).
MIT, (c) 2026 GreasyCratez.
"""
import math

from PIL import Image, ImageDraw

import bent_board as bb

bb.MASKS["karaoke"] = dict(sub=(14, 14, 16), pour=(31, 30, 33), hi=(44, 42, 46), hi2=(120, 34, 36), hatch=(112, 30, 34),
                          panel=(12, 11, 13), line=(236, 236, 232), dim=(226, 190, 186), edge=(4, 4, 5), bevel=(78, 74, 80))

_mascot = bb.mascot_mask


def _mascot_mask(kind, x, y, s=1.0):
    if kind != "hedgehog":
        return _mascot(kind, x, y, s)
    m = Image.new("L", (bb.W * bb.K, bb.H * bb.K), 0)
    d = ImageDraw.Draw(m)
    at = lambda px, py: (bb.P(x + px * s), bb.P(y + py * s))  # noqa: E731
    oval = lambda cx, cy, rx, ry, fill=255: d.ellipse([at(cx - rx, cy - ry), at(cx + rx, cy + ry)], fill=fill)  # noqa: E731
    w = lambda v: int(bb.P(v))  # noqa: E731
    for k in range(17):                                                     # the spines, a fan round the back
        a = math.radians(150 + 13.5 * k)
        bx, by = 72 + 40 * math.cos(a), 92 + 40 * math.sin(a)
        d.polygon([at(bx - 11 * math.sin(a), by + 11 * math.cos(a)), at(72 + 70 * math.cos(a), 92 + 70 * math.sin(a)),
                   at(bx + 11 * math.sin(a), by - 11 * math.cos(a))], fill=255)
    oval(72, 94, 44, 46)                                                    # body
    oval(92, 84, 25, 24, 0)
    oval(92, 84, 21, 20)                                                    # face
    d.polygon([at(104, 76), at(132, 92), at(104, 98)], fill=255)            # snout
    oval(132, 92, 5, 5)
    oval(96, 78, 3.6, 3.6, 0)                                               # eye
    oval(100, 101, 7, 9, 0)                                                 # open mouth, singing
    d.line([at(112, 134), at(120, 116)], fill=255, width=w(8))              # the microphone
    oval(122, 110, 11, 11)
    for k in (-1, 0, 1):
        d.line([at(113, 110 + 4 * k), at(131, 110 + 4 * k)], fill=0, width=w(1.6))
    d.line([at(92, 118), at(114, 128)], fill=255, width=w(9))               # the paw holding it
    for px in (52, 90):
        oval(px, 140, 13, 7)
    for nx, ny in ((150, 44), (170, 72)):                                   # two notes
        oval(nx, ny, 8, 6)
        d.line([at(nx + 7, ny), at(nx + 7, ny - 30), at(nx + 19, ny - 22)], fill=255, width=w(4))
    return m, [], []


bb.mascot_mask = _mascot_mask

# ---- the two-column layout -----------------------------------------------------------------------------------------
COL_X = (40, 962)                 # left / right column of panels
ROW_Y = (44, 186, 328, 470)       # the four panels of a column, top to bottom


def _slot_box(row, col):
    """row 0 = the left column (spec "top"), row 1 = the right column (spec "bottom"); col = place, top to bottom."""
    return COL_X[row], ROW_Y[col], bb.SLOT_W, bb.SLOT_H


def _qlink_rects():
    rows = (4, 3)                      # the right column has three controls
    return ["%d %d %d %d" % (x - 6, ROW_Y[0] - 6, bb.SLOT_W + 12, ROW_Y[n - 1] + bb.SLOT_H - ROW_Y[0] + 12) for x, n in zip(COL_X, rows)]


_layout = bb.control_layout


def _control_layout(ctl, row, col):
    out = _layout(ctl, row, col)
    for wd in out:
        if wd["kind"] == "bseg":                                  # the shared board's 40 px segments: finger size
            wd.update(y=wd["y"] - 4, h=48)
    return out


bb.control_layout = _control_layout
bb.slot_box = _slot_box
bb.qlink_rects = _qlink_rects
bb.SLOT_X = list(COL_X)


def qlink_columns(spec):
    """The two Q-Link banks as columns, top to bottom (parameter names)."""
    return [[c["param"] for c in spec["top"]], [c["param"] for c in spec["bottom"]]]


LPAD = bb.SLOT_W + 14
RPAD = -14


def lpad(k):
    return (COL_X[0] + LPAD, ROW_Y[k] + bb.SLOT_H + 14)


def rpad(k):
    return (COL_X[1] + RPAD, ROW_Y[k] - 14)


# ---- the parts -----------------------------------------------------------------------------------------------------
def parts(d, lyr):
    _ = lyr
    d.rounded_rectangle([bb.P(486), bb.P(556), bb.P(954), bb.P(587)], radius=bb.P(10), fill=(12, 11, 13, 255))   # a plate under the rev line
    ink = (236, 236, 232, 255)
    bb.dip(d, 640, 116, 16, 170, 46, ("ECHO CHIP",), socket=True, print_size=16)
    for xy, t in (((640, 180), "44 000 BITS, ONE AT A TIME"), ((446, 74), "shorted!"), ((478, 512), "starves"), ((800, 512), "latches"),
                  ((862, 290), "hums")):
        bb.silk_text(d, xy, t, 17, fill=ink, bold=True, anchor="mm")
    bb.dip(d, 478, 470, 8, 80, 34, ("CLOCK",), socket=False, print_size=13)
    bb.dip(d, 800, 470, 8, 80, 34, ("LATCH",), socket=False, print_size=13)
    bb.trimpot(d, 806, 260, 28, 65)
    bb.ceramic(d, 472, 300, 13, "1n")
    bb.glass_diode(d, 470, 380, (206, 110, 44), (30, 30, 30))
    bb.film_box(d, 788, 350, 50, 26, "REF")


SPEC = dict(
    mask="karaoke",
    title="KARAOKEZ",
    rev="REV GC-203",
    mascot=("hedgehog", 552, 252, 1.0),
    seed=203,
    top=[
        dict(kind="knob", param="Pin Short", name="Pin Short", pad_dx=LPAD, to=(440, 470), path=[lpad(0), (384, lpad(0)[1]), (384, 450), (404, 470), (440, 470)]),
        dict(kind="knob", param="Starve", name="Starve", pad_dx=LPAD, to=(555, 116), path=[lpad(1), (366, lpad(1)[1]), (366, 132), (382, 116), (555, 116)]),
        dict(kind="knob", param="Address", name="Address", pad_dx=LPAD, to=(459, 300), path=[lpad(2), (366, lpad(2)[1]), (402, 300), (459, 300)]),
        dict(kind="knob", param="Ref Sag", name="Ref Sag", pad_dx=LPAD, to=(452, 380), path=[lpad(3), (366, lpad(3)[1]), (400, 380), (452, 380)]),
    ],
    bottom=[
        dict(kind="knob", param="Latch Up", name="Latch Up", pad_dx=RPAD, to=(806, 246), path=[rpad(0), (906, rpad(0)[1]), (906, 230), (890, 246), (806, 246)]),
        dict(kind="knob", param="Hum", name="Hum", pad_dx=RPAD, to=(838, 470), path=[rpad(1), (936, rpad(1)[1]), (936, 454), (920, 470), (838, 470)]),
        dict(kind="toggle", param="Bend", name="BEND"),
    ],
    traces=[
        [(518, 470), (760, 470)],
        [(486, 300), (530, 300), (548, 282)],
        [(792, 260), (760, 260), (730, 230)],
        [(762, 350), (730, 350)],
    ],
    vias=[(548, 282), (730, 230)],
    parts=parts,
    tape=[],
    wires=[((555, 118), (520, 220), (720, 190), (788, 366), (214, 44, 38))],
    leads=[],
    glue=[],
    kapton=[],
    sticker=(706, 50, 5),
    notes=[],
    arrows=[],
    skulls=[(650, 514, 11)],
    stars=[(560, 52), (930, 560)],
    tag=(744, 512),
    legend=(574, 566),
)

PRODUCT = "Karaokez"
TABS = ["MAIN", "MORE", "BENT"]
ACTIVE = 2
DEMO = {"Pin Short": (0.35, "35 %"), "Starve": (0.5, "50 %"), "Address": (0.15, "15 %"), "Ref Sag": (0.0, "0 %"),
        "Latch Up": (0.6, "60 %"), "Hum": (0.45, "45 %"), "Bend": (1, "")}
