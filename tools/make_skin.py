#!/usr/bin/env python3
"""Karaokez skin: a full-page black module, painted and shaded here (Pillow and numpy, no 3D bake).

  MAIN  the big TIME knob with Feedback, Mix and Input under it; three red bat toggles joined in a Y (CRUSH) with
        Havoc; FILTER and MOVE columns; a window that shows the chip's bit stream getting coarser as Time goes up.
  MORE  wave, sync, level / stereo, ping-pong, duck, low keep / the three gate patterns.
  BENT  the circuit-bent board (tools/bent_board.py + tools/bent_spec.py).

Usage:  make_skin.py <build/params.json> <out skins dir> --preview <dir>
MIT, (c) 2026 GreasyCratez.
"""
import argparse
import json
import math
import os
import shutil
import sys

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.environ.get("MPC_SDK") or os.path.join(HERE, "..", "..", ".."), "tools"))
sys.path.insert(0, HERE)
from gen_ui import (Obj, obj, dump_json, entry, component_definition, action, button_data, knob_filmstrip_data,  # noqa: E402
                    knob_overlay_data, overlay_component)
import bent_board  # noqa: E402
import bent_spec  # noqa: E402
import gc_mark  # noqa: E402
import knobs  # noqa: E402

W, H, S = 1280, 628, 2                  # page, and the supersampling it is painted at
SEMI = os.path.join(HERE, "fonts", "BarlowSemiCondensed-SemiBold.ttf")
MED = os.path.join(HERE, "fonts", "BarlowSemiCondensed-Medium.ttf")
BOLD = os.path.join(HERE, "fonts", "TitilliumWeb-Bold.ttf")
WHITE, SOFT = (236, 236, 232), (188, 188, 186)
RED, ORANGE, INK = (214, 44, 38), (238, 130, 40), (18, 16, 16)
VALUE_COL = (250, 244, 232)
BG = "ff151516"

P = []
ID = {}


def font(path, size):
    return ImageFont.truetype(path, int(size))


def text(d, x, y, s, size, col=WHITE, path=SEMI, track=0.0, anchor="m"):
    """Print at screen position, letter spaced; anchor l / m / r, vertically centred."""
    f = font(path, size * S)
    widths = [f.getlength(c) for c in s]
    total = sum(widths) + track * S * (len(s) - 1)
    at = x * S - (total / 2 if anchor == "m" else total if anchor == "r" else 0)
    for c, w in zip(s, widths):
        d.text((at, y * S), c, font=f, fill=col, anchor="lm")
        at += w + track * S


def box(d, q, radius, **kw):
    if "width" in kw:
        kw["width"] = int(kw["width"] * S)
    d.rounded_rectangle([v * S for v in q], radius=radius * S, **kw)


def line(d, pts, col, width):
    d.line([(x * S, y * S) for x, y in pts], fill=col, width=int(width * S), joint="curve")


# ---- the metal ------------------------------------------------------------------------------------------------------
def aluminium():
    """matte black textured aluminium: a fine grain, lit from the upper left"""
    rng = np.random.default_rng(2399)
    grain = rng.normal(0, 1, (H * S, W * S)).astype(np.float32)
    grain = np.asarray(Image.fromarray(((grain * 40) + 128).clip(0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(1.1)),
                       np.float32) - 128
    lit = (grain - np.roll(grain, (3, 3), (0, 1))) * .28          # the grain's own little shadows
    yy, xx = np.mgrid[0:H * S, 0:W * S].astype(np.float32)
    wash = 30 - 14 * (xx / (W * S)) - 9 * (yy / (H * S))
    v = np.clip(wash + lit, 4, 70)
    return Image.fromarray(np.dstack([v, v, v * 1.04]).clip(0, 255).astype(np.uint8), "RGB").convert("RGBA")


def shadow(im, cx, cy, r, dx=5, dy=8, blur=8, strength=170):
    m = Image.new("L", im.size, 0)
    ImageDraw.Draw(m).ellipse([(cx - r + dx) * S, (cy - r + dy) * S, (cx + r + dx) * S, (cy + r + dy) * S], fill=strength)
    m = m.filter(ImageFilter.GaussianBlur(blur * S))
    im.paste((0, 0, 0, 255), (0, 0), m)


def dome(radius_px, colour, gloss=1.0, flat=.72, flutes=0, rim=0.0):
    """One round knob part seen from straight above, lit from the upper left: an RGBA square 2 r wide (supersampled)."""
    n = int(radius_px * 2) + 4
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32)
    x, y = (xx - n / 2 + .5) / radius_px, (yy - n / 2 + .5) / radius_px
    rr = np.sqrt(x * x + y * y)
    ang = np.arctan2(y, x)
    edge = np.clip((rr - flat) / (1 - flat), 0, 1)            # flat top, rounded shoulder
    slope = np.sin(edge * math.pi / 2) * .93
    nx, ny = x / (rr + 1e-6) * slope, y / (rr + 1e-6) * slope
    if flutes:
        f = np.sin(ang * flutes) * np.clip((rr - .8) / .12, 0, 1)
        nx += -np.sin(ang) * f * .45
        ny += np.cos(ang) * f * .45
    nz = np.sqrt(np.clip(1 - nx * nx - ny * ny, 0, 1))
    light = np.array([-.52, -.62, .59], np.float32)
    diff = np.clip(nx * light[0] + ny * light[1] + nz * light[2], 0, 1)
    half = light + np.array([0, 0, 1], np.float32)
    half /= np.linalg.norm(half)
    spec = np.clip(nx * half[0] + ny * half[1] + nz * half[2], 0, 1)
    sheen = np.exp(-(((x + .34) ** 2 + (y + .46) ** 2) / .11)) * .24 * gloss      # the soft window on the cap
    col = np.array(colour, np.float32)
    rgb = col * (.34 + .9 * diff[..., None]) + (spec ** 38 * 150 * gloss + sheen * 120)[..., None]
    if rim:
        rgb += (np.clip(1 - np.abs(rr - .96) / .035, 0, 1) * rim * np.clip(-(x + y), 0, 1) * 160)[..., None]
    a = np.clip((1 - rr) * radius_px + .5, 0, 1) * 255
    return Image.fromarray(np.dstack([rgb.clip(0, 255), a]).astype(np.uint8), "RGBA")


def put(im, part, cx, cy):
    im.alpha_composite(part, (int(round(cx * S - part.width / 2)), int(round(cy * S - part.height / 2))))


def knob_print(im, cx, cy, r, kind, ticks):
    """what does not turn: the printed scale, the shadow and the lamp's glow (the knob itself is a film strip)"""
    if kind in ("big", "red", "grey"):                                   # a white arc with a dot at each end
        ring, w, dot = (r * 1.12, r * .05, r * .068) if kind == "big" else (r * 1.165, r * .095, r * .125)
        d = ImageDraw.Draw(im)
        ends = knobs.SWEEP[kind]
        q = [(cx - ring - w / 2) * S, (cy - ring - w / 2) * S, (cx + ring + w / 2) * S, (cy + ring + w / 2) * S]
        d.arc(q, -90 - ends, -90 + ends, fill=WHITE, width=int(round(w * S)))
        for a in (-ends, ends):
            x, y = cx + ring * math.sin(math.radians(a)), cy - ring * math.cos(math.radians(a))
            d.ellipse([(x - dot) * S, (y - dot) * S, (x + dot) * S, (y + dot) * S], fill=WHITE)
        shadow(im, cx, cy, r * .98, 1, r * .03, max(1.5, r * .02), 200)
        return
    scale(ImageDraw.Draw(im), cx, cy, r, ticks)
    shadow(im, cx, cy, r, r * .09, r * .17, max(3, r * .09))
    if kind == "amber":
        light(im, cx, cy, r * 1.55, (255, 168, 40), 170, 1.1)


def light(im, cx, cy, r, colour, strength, sharp=1.0):
    """a soft round light, mixed over what is there"""
    n = int(r * 2 * S) + 2
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32)
    rr = np.sqrt((xx - n / 2 + .5) ** 2 + (yy - n / 2 + .5) ** 2) / (r * S)
    a = np.clip(1 - rr, 0, 1) ** sharp * strength
    put(im, Image.fromarray(np.dstack([np.full((n, n), c, np.float32) for c in colour] + [a.clip(0, 255)]).astype(np.uint8), "RGBA"), cx, cy)


def scale(d, cx, cy, r, ticks=11, col=SOFT):
    for i in range(ticks):
        a = math.radians(-135 + 270 * i / (ticks - 1))
        ux, uy = math.sin(a), -math.cos(a)
        big = i in (0, ticks // 2, ticks - 1)
        line(d, [(cx + ux * (r + 4), cy + uy * (r + 4)), (cx + ux * (r + (11 if big else 8)), cy + uy * (r + (11 if big else 8)))],
             col, 2 if big else 1.2)


def screw(im, cx, cy):
    shadow(im, cx, cy, 10, 2, 3, 2)
    put(im, dome(10 * S, (168, 170, 176), gloss=1.2, flat=.5), cx, cy)
    d = ImageDraw.Draw(im)
    for a in (20, 110):
        ux, uy = math.cos(math.radians(a)), math.sin(math.radians(a))
        line(d, [(cx - ux * 5.5, cy - uy * 5.5), (cx + ux * 5.5, cy + uy * 5.5)], (52, 54, 58), 2.4)


def glass(d, q):
    box(d, q, 6, fill=(7, 7, 9))
    box(d, q, 6, outline=(96, 96, 100), width=1.2)


def pill(d, x, y, s, size=21, fill=ORANGE, ink=INK, anchor="l"):
    f = font(SEMI, size * S)
    w = (f.getlength(s) + 1.2 * S * (len(s) - 1)) / S + 24
    x0 = x if anchor == "l" else x - w / 2
    box(d, (x0, y - 14, x0 + w, y + 14), 14, fill=fill)
    text(d, x0 + 12, y, s, size, ink, track=1.2, anchor="l")


def toggle_picture(on, left=False, pad=0):
    """a red bat toggle in a round nickel collar, seen a little from the front (up = on), with its lamp and ON / OFF beside it, at
    least 8 px clear of the washer; left puts them on the left side"""
    k = 4
    w, h = 124, 84 + pad               # pad: room above, so that the name on the panel is part of the touch area
    big = Image.new("RGBA", (w * k, h * k), (0, 0, 0, 0))
    cx, cy = (82 if left else 42), pad + 42

    def P_(x, y):
        return (x * k, y * k)
    sh = Image.new("L", big.size, 0)
    way = -1 if on else 1
    tipy = cy + way * 23
    ImageDraw.Draw(sh).ellipse([P_(cx - 13, tipy - 11), P_(cx + 21, tipy + 23)], fill=170)
    sh = sh.filter(ImageFilter.GaussianBlur(3 * k)).crop((0, 0, w * k, h * k))
    n = 2 * 26 * k                                         # the round nickel collar, brighter at the top, and its dark throat
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32)
    x, y = (xx - n / 2 + .5) / k, (yy - n / 2 + .5) / k
    rr = np.hypot(x, y) + 1e-6
    v = 150 - 70 * y / rr + 34 * np.cos(3 * np.arctan2(y, x) + .6)
    v = np.where(np.abs(rr - 19.4) > 2.2, v * .72, v)
    throat = 26 + 46 * np.clip((rr - 6) / 10, 0, 1) * np.clip(.5 + y / 30, 0, 1)
    v = np.where(rr < 16, throat, v)
    a = np.clip((22.5 - rr) * k + .5, 0, 1) * 255
    collar = Image.fromarray(np.dstack([(v * 1.02).clip(0, 255), v.clip(0, 255), (v * .96).clip(0, 255), a]).astype(np.uint8), "RGBA")
    big.alpha_composite(collar, (int(cx * k - n / 2), int(cy * k - n / 2)))
    big.paste((0, 0, 0, 255), (0, 0), sh)
    d = ImageDraw.Draw(big)
    # the red rubber cap on the lever: a sleeve coming out of the throat, a crease, and the round tip nearest the eye
    for i in range(20):                                    # shaded across, darker at the sides
        q = i / 19
        half0, half1 = 11 * (1 - q), 15 * (1 - q)
        c = (int(92 + 74 * q), int(12 + 12 * q), int(14 + 12 * q), 255)
        d.ellipse([P_(cx - half0, cy + way * 2 - half0), P_(cx + half0, cy + way * 2 + half0)], fill=c)
        d.polygon([P_(cx - half0, cy + way * 2), P_(cx - half1, tipy), P_(cx + half1, tipy), P_(cx + half0, cy + way * 2)], fill=c)
    d.arc([P_(cx - 13, cy + way * 9 - 11), P_(cx + 13, cy + way * 9 + 11)], 205 if way > 0 else 25, 335 if way > 0 else 155, fill=(214, 116, 110, 255), width=int(1.2 * k))
    tip = dome(17 * k, (204, 28, 28), gloss=.5, flat=.05)
    big.alpha_composite(tip, (int(cx * k - tip.width / 2), int(tipy * k - tip.height / 2)))
    d = ImageDraw.Draw(big)
    for x0, x1 in ((-3.4, -.6), (.8, 3.4)):                # the window's two panes in the shine
        d.rounded_rectangle([P_(cx + x0, tipy + 1), P_(cx + x1, tipy + 6.5)], radius=k, fill=(240, 150, 146, 255))
    f = font(SEMI, 23 * k)
    side = -1 if left else 1
    d.text(P_(cx + side * 61, cy + 11), "ON" if on else "OFF", font=f, fill=(255, 122, 104, 255) if on else (176, 176, 174, 255), anchor="mm")
    lx = cx + side * 60
    d.ellipse([P_(lx - 6, cy - 20), P_(lx + 6, cy - 8)], fill=(255, 70, 50, 255) if on else (96, 36, 34, 255),
              outline=(150, 150, 154, 255), width=k)
    return big.resize((w, h), Image.LANCZOS)


def key_picture(on, label, size=(200, 66)):
    k = 4
    w, h = size
    im = Image.new("RGBA", (w * k, h * k), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    y = 3 if on else 0
    d.rounded_rectangle([0, 6 * k, w * k - 1, h * k - 1], radius=12 * k, fill=(0, 0, 0, 170))
    d.rounded_rectangle([0, y * k, w * k - 1, (h - 7 + y) * k], radius=12 * k, fill=(206, 40, 34, 255) if on else (70, 24, 24, 255))
    d.rounded_rectangle([3 * k, (y + 3) * k, (w - 3) * k, (h - 10 + y) * k], radius=9 * k,
                        outline=(255, 150, 130, 255) if on else (150, 70, 66, 255), width=2 * k)
    d.text((w * k / 2, ((h - 7) / 2 + y) * k), label, font=font(BOLD, 24 * k), fill=(255, 248, 236, 255) if on else (216, 196, 192, 255), anchor="mm")
    return im.resize((w, h), Image.LANCZOS)


def bitstream(frames=31, w=556, h=70):
    """the chip's own picture: the wave as the integrator rebuilds it, and the bits under it; coarser as Time grows"""
    k = 3
    strip = Image.new("RGBA", (w, h * frames), (0, 0, 0, 0))
    for f in range(frames):
        x = f / (frames - 1)
        t = .03 * math.exp(5.956 * x - 1.756 * x * x)
        bits = max(34, min(560, int(17 / t)))                    # bits shown across the window: fewer as the clock slows
        im = Image.new("RGBA", (w * k, h * k), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        mid, amp = 25, 19
        wave_at = lambda u: math.sin(u * math.tau * 2.0)  # noqa: E731
        d.line([(u * k, (mid - amp * wave_at(u / w)) * k) for u in range(0, w + 1, 2)], fill=(120, 122, 130, 255), width=k)
        step = min(.55, 9.5 / bits)
        e, pts, got = 0.0, [(0, mid * k)], []
        for i in range(bits):
            u = (i + 1) / bits
            bit = wave_at(u) > e
            e += step if bit else -step
            got.append(bit)
            x0, x1 = i * w / bits, (i + 1) * w / bits
            y = (mid - amp * e) * k
            pts += [(x0 * k, y), (x1 * k, y)]
        d.line(pts, fill=(255, 92, 70, 255), width=int(1.8 * k))
        for i, bit in enumerate(got):
            x0, x1 = i * w / bits, (i + 1) * w / bits
            if bit:
                d.rectangle([x0 * k, 52 * k, max(x0 + .7, x1 - 1) * k, 68 * k], fill=(236, 236, 232, 255))
            else:
                d.rectangle([x0 * k, 64 * k, max(x0 + .7, x1 - 1) * k, 68 * k], fill=(150, 150, 150, 255))
        strip.paste(im.resize((w, h), Image.LANCZOS), (0, f * h))
    return strip


# ---- layout ---------------------------------------------------------------------------------------------------------
TIME_AT, TIME_R = (196, 180), 104
COL_X = (22, 382, 672, 972)
GLASS_H = 36
STRIPS = {}                                          # name -> (size, frames, image)


def cell_small(col, row):
    """column 1 under the big knob"""
    y = 340 + 90 * row
    return dict(rect=(24, y, 346, 88), knob=(78, y + 44), r=35, name=(128, y + 23), glass=(128, y + 40, 170, GLASS_H))


def cell_side(c, row):
    x, y = COL_X[c], 170 + 108 * row
    return dict(rect=(x + 6, y, 278, 106), knob=(x + 52, y + 57), r=35, name=(x + 100, y + 26), glass=(x + 100, y + 48, 176, GLASS_H + 4))


MORE_X = (40, 452, 864)


def cell_more(c, row):
    x, y = MORE_X[c], 110 + 122 * row
    return dict(rect=(x, y, 376, 116), knob=(x + 66, y + 60), r=40, name=(x + 128, y + 30), glass=(x + 128, y + 52, 224, 42))


# a Y with the same arms left and right: two switches at the top, the third centred under them (Q-Links read them in turn)
TOGGLES = {"Crush Mush": (466, 150), "Crush Clock": (578, 150), "Crush Memory": (522, 310)}
HAVOC = (422, 434, 200, 66)

PAGE1 = [["Time", "Feedback", "Mix", "Input"], ["Crush Mush", "Crush Clock", "Crush Memory", "Havoc"], ["Cutoff", "Peak", "Place", "Hiss"],
         ["Rate", "Depth", "Shape", "Target"]]
PAGE2 = [["Wave", "Time Sync", "LFO Sync", "Level"], ["Stereo", "Ping-Pong", "Duck", "Low Keep"], ["Gate Mush", "Gate Clock", "Gate Memory"]]
KIND = {"Time": "big", "Feedback": "red", "Mix": "red", "Input": "grey", "Rate": "amber"}      # the rest are black
DEMO = {"Time": .42, "Crush Mush": 0, "Crush Clock": 0, "Crush Memory": 0}


class Page:
    def __init__(self):
        self.bg = aluminium()
        self.kids = []
        self.fg = []          # what the preview lays over the plate: (kind, args)
        self.touch = []
        self.cols = []

    def d(self):
        return ImageDraw.Draw(self.bg)


def pstrip(kind, r):
    name = "knob_%s_%d.png" % (kind, r)
    if name not in STRIPS:
        frames = 65 if r > 60 else 101
        STRIPS[name] = (int(r * 2), frames, knobs.strip(r, frames, kind))
    return name


def knob(pg, defs, name, c, kind=None):
    i = ID[name]
    cx, cy = c["knob"]
    r = c["r"]
    kind = kind or KIND.get(name, "black")
    knob_print(pg.bg, cx, cy, r, kind, len(P[i]["choices"]) if P[i].get("choices") else 11)
    gx, gy, gw, gh = c["glass"]
    glass(pg.d(), (gx, gy, gx + gw, gy + gh))
    x, y, w, h = c["rect"]
    strip = pstrip(kind, r)
    n, frames, _ = STRIPS[strip]
    size = 27 if r < 60 else 30
    key = kind + " cell %d %d %d %d %d %d" % (w, h, int(cx - x), int(cy - y), int(gx - x), int(gy - y))
    if key not in defs:
        defs[key] = component_definition(
            [action("Mouse Down", "Q-Link", "Data", ""), action("Double Click", "Show Overlay", "Data", "knob overlay"),
             action("Enter Pressed", "Show Overlay", "Data", "knob overlay")],
            [entry("focus", "Focus", obj(("version", 1), ("backgroundColour", "10ffffff"), ("outlineColour", "ffee8228"),
                                         ("backgroundInset", 1.0), ("outlineThickness", 2.0)), "0 0 %d %d" % (w, h), "No", "Show", "WhenFocussed"),
             entry("knob", "Knob", knob_filmstrip_data(strip, frames), "%d %d %d %d" % (cx - x - n / 2, cy - y - n / 2, n, n), "No", "Show", "Always"),
             entry("value", "Label", value_label(size), "%d %d %d %d" % (gx - x + 6, gy - y, gw - 12, gh), "No", "Show", "Always")],
            "00000000")
    pg.kids.append(entry(name, key, obj(("version", 1), ("handleName", "Data")), "%d %d %d %d" % (x, y, w, h), "Yes", "Hide", "Always",
                         remap=[("Data", "Parameter %d" % i)]))
    pg.touch.append((name, x, y, w, h))
    pg.fg.append(("knob", name, strip, (int(cx - n / 2), int(cy - n / 2))))
    pg.fg.append(("text", name, (gx + gw / 2, gy + gh / 2), size))


def value_label(size):
    return obj(("version", 1),
               ("textStyle", obj(("version", 1), ("font", obj(("version", 1), ("name", "Titillium Web"), ("style", "SemiBold"), ("height", float(size)))),
                                 ("colour", "ff%02x%02x%02x" % VALUE_COL), ("justification", "horizontallyCentred verticallyCentred"),
                                 ("case", "Original"))),
               ("type", "Value"), ("handleName", "Data"))


def button(pg, assets, name, q, on, off):
    i = ID[name]
    fon, foff = "%s_on.png" % name.lower().replace(" ", "_").replace("-", "_"), "%s_off.png" % name.lower().replace(" ", "_").replace("-", "_")
    assets[fon], assets[foff] = on, off
    x, y, w, h = q
    pg.kids.append(entry(name, "Button", button_data(fon, foff, 1, 1), "%d %d %d %d" % q, "No", "Hide", "Always",
                         remap=[("Data", "Parameter %d" % i)]))
    pg.touch.append((name, x, y, w, h))
    pg.fg.append(("button", name, (fon, foff), (x, y)))


def frame_box(pg, q):
    pg.cols.append("%d %d %d %d" % q)


def mark(pg, x, y, w):
    gc_mark.stamp(pg.bg, x * S, (y - w / gc_mark.ASPECT / 2) * S, w * S, WHITE)


def main_page(defs, assets):
    pg = Page()
    d = pg.d()
    for x, y in ((18, 18), (1262, 18), (18, 610), (1262, 610)):
        screw(pg.bg, x, y)
    d = pg.d()
    # thin white joining lines
    tx, ty = TIME_AT
    line(d, [(tx - 118, ty), (27, ty), (27, 564), (36, 564)], WHITE, 3)          # round the outside of all the print
    for y in (384, 474):
        line(d, [(27, y), (36, y)], WHITE, 3)
    for x in (377, 667):
        line(d, [(x, 64), (x, 600)], (120, 120, 122), 1.2)
    line(d, [(967, 170), (967, 600)], (120, 120, 122), 1.2)
    text(d, tx, 34, "KARAOKEZ", 40, WHITE, BOLD, track=6)
    text(d, 56, 84, "TIME", 26, WHITE, track=2.4)
    for i, s in enumerate(("FAST", "CLEAN")):
        text(d, 72, 262 + 24 * i, s, 22, WHITE if not i else SOFT, track=1.0)
    for i, s in enumerate(("SLOW", "CRUSH")):
        text(d, 334, 262 + 24 * i, s, 22, WHITE if not i else (255, 122, 104), track=1.0)
    knob(pg, defs, "Time", dict(rect=(24, 62, 346, 274), knob=TIME_AT, r=TIME_R, glass=(126, 296, 140, 38)))
    for row, name in enumerate(("Feedback", "Mix", "Input")):
        c = cell_small(0, row)
        d = pg.d()
        text(d, c["name"][0], c["name"][1], {"Mix": "DRY / WET", "Input": "INPUT"}.get(name, name.upper()), 22, WHITE, track=1.6, anchor="l")
        knob(pg, defs, name, c)
    frame_box(pg, (20, 58, 354, 554))

    # CRUSH: three toggles joined in a Y, the word under it, Havoc below
    d = pg.d()
    text(d, 522, 34, "CRUSH", 40, WHITE, BOLD, track=8)
    j = (522, 230)
    for name, (x, y) in TOGGLES.items():
        line(d, [(x, y), j], WHITE, 4)
    d.ellipse([(j[0] - 2) * S, (j[1] - 2) * S, (j[0] + 2) * S, (j[1] + 2) * S], fill=WHITE)
    for name, (x, y) in TOGGLES.items():
        d = pg.d()
        d.ellipse([(x - 34) * S, (y - 34) * S, (x + 34) * S, (y + 34) * S], fill=(7, 7, 8), outline=(58, 58, 62), width=S)
        pill(d, x, y + 58 if name == "Crush Memory" else y - 60, name[6:].upper(), 21, fill=(232, 232, 228), anchor="m")
        left = name == "Crush Mush"
        pad = 0 if name == "Crush Memory" else 34
        button(pg, assets, name, (x - (82 if left else 42), y - 42 - pad, 124, 84 + pad), toggle_picture(True, left, pad),
               toggle_picture(False, left, pad))
    d = pg.d()
    line(d, [(522, 384), (522, 432)], WHITE, 4)
    button(pg, assets, "Havoc", HAVOC, key_picture(True, "HAVOC"), key_picture(False, "HAVOC"))
    d = pg.d()
    text(d, 522, 522, "RUNAWAY, HELD IN", 20, SOFT, MED, track=1.0)
    frame_box(pg, (376, 66, 292, 442))

    # the chip window
    glass(d, (678, 26, 1240, 124))
    text(d, 682, 140, "THE BIT STREAM", 20, SOFT, track=2.0, anchor="l")
    text(d, 1234, 140, "1 BIT, 44 000 OF THEM", 20, SOFT, MED, track=1.0, anchor="r")
    STRIPS["bits.png"] = (556, 31, bitstream())
    pg.kids.append(entry("bit stream", "Image", obj(("version", 2), ("imageType", "FilmStrip"), ("colour", "0"), ("image", "bits.png"), ("numFrames", 31),
                                                    ("handleName", "Data")), "681 40 556 70", "No", "Show", "Always",
                         remap=[("Data", "Parameter %d" % ID["Time"])]))
    pg.fg.append(("film", "Time", "bits.png", (681, 40)))

    for c, title in ((2, "FILTER"), (3, "MOVE")):
        d = pg.d()
        x = COL_X[c]
        text(d, x + 142, 164, title, 22, WHITE, BOLD, track=4)
        line(d, [(x + 10, 164), (x + 92, 164)], SOFT, 1.4)
        line(d, [(x + 192, 164), (x + 274, 164)], SOFT, 1.4)
        for row, name in enumerate(PAGE1[c]):
            cc = cell_side(c, row)
            cc["rect"] = (x + 6, 176 + 108 * row, 278, 106)
            cc["knob"] = (x + 52, 176 + 108 * row + 52)
            cc["name"] = (x + 100, 176 + 108 * row + 24)
            cc["glass"] = (x + 100, 176 + 108 * row + 46, 176, 40)
            pill(pg.d(), cc["name"][0], cc["name"][1], name.upper(), 21)
            knob(pg, defs, name, cc)
        frame_box(pg, (x + 4, 174, 282, 434))
    mark(pg, 522, 578, 90)
    return pg


def more_page(defs, assets):
    pg = Page()
    for x, y in ((18, 18), (1262, 18), (18, 610), (1262, 610)):
        screw(pg.bg, x, y)
    d = pg.d()
    text(d, 640, 36, "KARAOKEZ", 38, WHITE, BOLD, track=6)
    mark(pg, 96, 38, 90)
    heads = ("SYNC AND OUTPUT", "TWO CHIPS AND DRY", "CRUSH GATES")
    for c, head in enumerate(heads):
        d = pg.d()
        x = MORE_X[c]
        text(d, x + 188, 90, head, 22, WHITE, BOLD, track=2.4)
        line(d, [(x + 6, 104), (x + 370, 104)], SOFT, 1.4)
        for row, name in enumerate(PAGE2[c]):
            cc = cell_more(c, row)
            label = {"Wave": "LFO WAVE", "Gate Mush": "GATE MUSH", "Gate Clock": "GATE CLOCK", "Gate Memory": "GATE MEMORY"}.get(name, name.upper())
            pill(pg.d(), cc["name"][0], cc["name"][1], label, 21)
            if name == "Ping-Pong":
                x0, y0, w, h = cc["rect"]
                button(pg, assets, name, (x + 128, y0 + 48, 200, 66), key_picture(True, "ON"), key_picture(False, "OFF"))
            else:
                knob(pg, defs, name, cc)
        frame_box(pg, (x, 110, 376, 122 * len(PAGE2[c])))
    d = pg.d()
    for i, s in enumerate(("Turn a CRUSH switch on, then", "choose a pattern: it chops the", "damage in time with the MPC.")):
        text(d, MORE_X[2] + 188, 512 + 28 * i, s, 22, SOFT, MED)
    return pg


def preview(pg, assets, values, texts, rects=False):
    im = pg.plate.copy()
    for item in pg.fg:
        kind, name = item[0], item[1]
        i = ID[name]
        v = values.get(name, DEMO.get(name, P[i]["default"]))
        if kind in ("knob", "film"):
            n, frames, strip = STRIPS[item[2]]
            h = strip.height // frames
            f = int(round(v * (frames - 1)))
            im.alpha_composite(strip.crop((0, f * h, strip.width, (f + 1) * h)), item[3])
        elif kind == "button":
            im.alpha_composite(assets[item[2][0 if v >= .5 else 1]], item[3])
        else:
            ImageDraw.Draw(im).text(item[2], texts.get(name, P[i]["display"]), font=font(SEMI, item[3] * .92), fill=VALUE_COL, anchor="mm")
    if rects:
        d = ImageDraw.Draw(im)
        for q in pg.cols:
            x, y, w, h = map(int, q.split())
            d.rounded_rectangle([x, y, x + w, y + h], radius=10, outline=(255, 190, 40), width=2)
    return im


def qmap(cols):
    m = {13 + c - 4 * r: ID[n] for c, col in enumerate(cols) for r, n in enumerate(col)}
    return Obj(("Q-Link %d" % q, m.get(q, -1)) for q in range(1, 17))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("params")
    ap.add_argument("out")
    ap.add_argument("--preview", required=True)
    a = ap.parse_args()
    global P
    P = json.load(open(a.params, encoding="utf-8"))["params"]
    ID.update({p["name"]: k for k, p in enumerate(P)})
    for path in (a.out, a.preview):
        if os.path.isdir(path):
            shutil.rmtree(path)
        os.makedirs(path)

    def H_(name):
        return "Parameter %d" % ID[name]

    assets, defs = {}, {}
    pages = [("MAIN", "bg_main.png", main_page(defs, assets), PAGE1), ("MORE", "bg_more.png", more_page(defs, assets), PAGE2)]
    for name, bgfile, pg, _ in pages:
        pg.plate = pg.bg.resize((W, H), Image.LANCZOS)
        assets[bgfile] = pg.plate.convert("RGB")
        for k in range(len(pg.touch)):
            for m in range(k + 1, len(pg.touch)):
                (na, ax, ay, aw, ah), (nb, bx, by, bw, bh) = pg.touch[k], pg.touch[m]
                if ax < bx + bw and bx < ax + aw and ay < by + bh and by < ay + ah:
                    sys.exit("make_skin: touch areas overlap on %s: %s / %s" % (name, na, nb))
    for n, (_, _, strip) in STRIPS.items():
        assets[n] = strip
    bg_bent = bent_board.render_page(bent_spec.SPEC)
    assets["bg_bent.png"] = bg_bent
    assets.update(bent_board.make_assets(bent_spec.SPEC))
    for n, im in assets.items():
        im.save(os.path.join(a.out, n), optimize=True)

    placed = {t[0] for _, _, pg, _ in pages for t in pg.touch} | {c["param"] for c in bent_spec.SPEC["top"] + bent_spec.SPEC["bottom"]}
    missing = [p["name"] for p in P if p["name"] not in placed]
    if missing:
        sys.exit("make_skin: not on any page: %s" % missing)

    bdefs, bchildren, brects = bent_board.tui_page(bent_spec.SPEC, H_)
    all_defs = dict(defs)
    all_defs.update(bdefs)
    all_defs["knob overlay"] = overlay_component("KnobOverlay", knob_overlay_data(False), BG)

    def tab(name, i, kids, bgfile, rects):
        return obj(("version", 1), ("tabName", name), ("fnKeyIndex", i), ("fnKeySubIndex", 0),
                   ("componentDefinition", component_definition([], kids, BG, bg_image=bgfile)), ("qlinkBoundsData", rects))
    tabs = [tab(n, i, pg.kids, bgfile, pg.cols) for i, (n, bgfile, pg, _) in enumerate(pages)]
    tabs.append(tab("BENT", len(pages), bchildren, "bg_bent.png", brects))
    info = obj(("version", 1), ("type", "CompleteDescription"))
    strings = [obj(("key", "Parameter %d" % k), ("value", p["choices"] if p["kind"] == "choice" else ["Off", "On"]))
               for k, p in enumerate(P) if p["kind"] in ("choice", "bool")]
    tui = obj(("version", 1),
              ("componentDefinitions", obj(("version", 2), ("importFiles", []),
                                           ("localComponentDefinitions", [obj(("key", k), ("value", v)) for k, v in all_defs.items()]))),
              ("replacementStrings", strings), ("info", info), ("tabs", tabs))
    cols = [PAGE1, PAGE2, bent_spec.qlink_columns(bent_spec.SPEC)]
    links = [obj(("Tab", i + 1), ("SubTab", 1), ("Bank Direction", "Column"), ("Q-Links", qmap(c))) for i, c in enumerate(cols)]
    q = obj(("version", 4), ("info", info), ("Screen Mode Q-Links", obj(("version", 4), ("map", links))), ("Program Mode Q-Links", qmap(PAGE1)))
    for fn, data in (("TUI.json", obj(("pageData", tui))), ("Q-Links.json", q)):
        with open(os.path.join(a.out, fn), "w", encoding="utf-8", newline="\n") as f:
            f.write(dump_json(data) + "\n")

    held = {"Time": 1.0, "Crush Mush": 1, "Crush Clock": 1, "Crush Memory": 1, "Havoc": 1, "Ping-Pong": 1, "Feedback": 1.0, "Mix": 1.0,
            "Cutoff": 0.0, "Place": 0, "Depth": 1.0, "Target": 1.0, "Wave": 1.0}
    held_text = {"Time": "2.00 s", "Feedback": "110 %", "Mix": "100 %", "Cutoff": "80 Hz", "Place": "In Loop", "Depth": "100 %", "Target": "Both",
                 "Wave": "Square"}
    for i, (name, _, pg, _) in enumerate(pages):
        preview(pg, assets, {}, {}).convert("RGB").save(os.path.join(a.preview, "%d-%s.png" % (i + 1, name)))
        preview(pg, assets, {}, {}, True).convert("RGB").save(os.path.join(a.preview, "%d-%s (Q-Link frames).png" % (i + 1, name)))
        preview(pg, assets, held, held_text).convert("RGB").save(os.path.join(a.preview, "%d-%s (all up).png" % (i + 1, name)))
    bent_board.page_with_widgets(bg_bent, bent_spec.SPEC, assets, bent_spec.DEMO).convert("RGB").save(os.path.join(a.preview, "3-BENT.png"))
    total = sum(os.path.getsize(os.path.join(a.out, n)) for n in os.listdir(a.out))
    unpacked = sum(im.width * im.height * 4 for im in assets.values())
    print("make_skin: %d files, %.1f KB, %.1f MB unpacked" % (len(os.listdir(a.out)), total / 1024, unpacked / 1e6))


if __name__ == "__main__":
    main()
