"""knobs.py - Karaokez's knobs, seen from straight above. The whole knob turns; the light stays where it is.

  big    a smoked skirt with a dot, and a flat grey cap with seven soft lobes and a square white bar
  red    a flat cap with eight round bites, on a clear skirt that shows in the bites (grey: the same in grey)
  black  a small ribbed black knob
  amber  the same knob in clear plastic with a lamp inside

All lengths are parts of the skirt's radius. MIT, (c) 2026 GreasyCratez.
"""
import math
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from PIL import Image

SWEEP = {"big": 150, "red": 150, "grey": 150, "black": 135, "amber": 135}      # degrees each side of noon


def _mix(rgb, col, a):
    a = np.clip(a, 0, 1)[..., None]
    return rgb * (1 - a) + np.asarray(col, np.float32) * a


def _frame(r_px, deg, kind, k):
    n = int(r_px * 2 * k)
    R = (n / 2 - k * .5)
    px = 1 / R                                                       # one fine pixel, for soft edges
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32)
    x, y = (xx - n / 2 + .5) / R, (yy - n / 2 + .5) / R
    rr = np.hypot(x, y) + 1e-6
    nx, ny = x / rr, y / rr
    a = math.radians(deg)
    u, v = x * math.cos(a) + y * math.sin(a), x * math.sin(a) - y * math.cos(a)       # u across the pointer, v along it
    th = np.arctan2(u, v)
    inside = lambda d, soft=1.5: np.clip(.5 - d / (soft * px), 0, 1)                  # noqa: E731
    ring = lambda d, w: np.exp(-(d / w) ** 2)                                         # noqa: E731
    rgb = np.zeros((n, n, 3), np.float32)
    alpha = inside(rr - 1)

    def bar(rgb, v0, v1, half, round_=0.0):
        d = np.maximum(np.abs(u) - half + round_, np.maximum(v0 - v, v - v1) + round_)
        if round_:
            d = np.hypot(np.maximum(np.abs(u) - half + round_, 0), np.maximum(np.maximum(v0 - v, v - v1) + round_, 0)) - round_
        rgb = _mix(rgb, (0, 0, 0), .35 * np.clip(.5 - (d - .012) / .03, 0, 1))
        return _mix(rgb, (240, 240, 238), inside(d))

    if kind == "big":
        rgb[:] = (61, 63, 67)
        rgb += (-14 * y + 7 * np.abs(x) - 6)[..., None]                                # darker towards the player
        rgb = _mix(rgb, (98, 101, 106), .55 * ring(rr - .975, .02) * np.clip(.4 - ny * .6, 0, 1))
        edge = rr - (.745 + .062 * ((1 + np.cos(7 * th)) / 2) ** 1.1)
        rgb = _mix(rgb, (20, 20, 22), .55 * np.clip(1 - np.clip(edge, 0, 1) / .05, 0, 1) * np.clip(.55 + ny * .45, 0, 1))
        side = np.abs(nx) ** 3.2                                                       # the walls catch a light on each side
        wall = np.array([70, 73, 78], np.float32) + side[..., None] * np.array([54, 60, 66], np.float32)
        cap = inside(edge)
        rgb = rgb * (1 - cap[..., None]) + wall * cap[..., None]
        rgb = _mix(rgb, (150, 154, 160), .75 * ring(edge + .008, .009) * (.35 + .65 * np.maximum(side, np.clip(-ny, 0, 1))))
        face = np.array([75, 78, 83], np.float32) - (5 * y + 3 * x)[..., None]
        top = inside(edge + .15, 3)
        rgb = rgb * (1 - top[..., None]) + face * top[..., None]
        rgb = _mix(rgb, (238, 238, 236), inside(np.hypot(u, v - .895) - .06))
        rgb = bar(rgb, -.02, .67, .042)
    elif kind in ("red", "grey"):
        base = np.array({"red": (182, 26, 25), "grey": (80, 84, 91)}[kind], np.float32)
        glow = np.array({"red": (220, 96, 92), "grey": (142, 148, 156)}[kind], np.float32)
        tint = np.array({"red": (58, 12, 16), "grey": (28, 29, 33)}[kind], np.float32)
        rgb[:] = tint
        # eight bites, each between two lobes; the pointer runs down the middle of a lobe
        t = (th + math.tau / 16 + math.pi) % (math.tau / 8) - math.tau / 16
        bite = np.hypot(rr * np.cos(t) - 1.0, rr * np.sin(t)) - .20
        edge = np.maximum(rr - .92, -bite)
        lit = np.clip(.45 - .55 * ny + .35 * np.abs(nx), 0, 1)
        rgb = _mix(rgb, (206, 206, 212), .85 * lit * ring(rr - .955, .022))             # the clear rim
        rgb = _mix(rgb, (226, 226, 230), .9 * lit * ring(bite + .035, .022) * (rr < .98))   # the far wall of each bite
        cap = inside(edge)
        rgb = rgb * (1 - cap[..., None]) + base * cap[..., None]
        band = np.clip((-x - .66) / .10, 0, 1) * .55 + np.clip((x - .78) / .10, 0, 1) * .30
        rgb = _mix(rgb, glow, cap * band)
        rgb = _mix(rgb, glow, cap * .55 * ring(edge + .045, .022) * lit)                # the rounded shoulder
        rgb = _mix(rgb, tint, .5 * ring(edge, .016))
        rgb += (cap * 12 * np.exp(-((x + .35) ** 2 + (y + .3) ** 2) / .12))[..., None]
        rgb = bar(rgb, -.02, .74, .062, .03)
    else:
        amber = kind == "amber"
        ribs = 38
        w = np.cos(ribs * th)
        slope = -np.sin(ribs * th)                                                     # each rib's own two sides
        shade = np.clip(.5 + .28 * (-nx * .55 - ny * .75) + .30 * slope * (nx * .75 - ny * .55) + .16 * w, 0, 1)
        lo, hi = (((120, 62, 4), (255, 206, 92)) if amber else ((8, 8, 9), (108, 110, 116)))
        rgb = np.array(lo, np.float32) + shade[..., None] * (np.array(hi, np.float32) - np.array(lo, np.float32))
        alpha = inside(rr - (.98 + .014 * w))
        top = inside(rr - .80, 2)
        face = np.array((242, 158, 34) if amber else (37, 38, 41), np.float32) + ((-x * .5 - y * .8) * (18 if amber else 13))[..., None]
        if amber:                                                                      # the lamp under the clear cap
            face = _mix(face, (255, 236, 160), .95 * np.exp(-(rr / .42) ** 2))
        rgb = rgb * (1 - top[..., None]) + face * top[..., None]
        rgb = _mix(rgb, (255, 238, 180) if amber else (150, 152, 158), ring(rr - .80, .028) * np.clip(.25 - .45 * nx - .65 * ny, .08, .9))
        rgb = _mix(rgb, (0, 0, 0), (.25 if amber else .5) * ring(rr - .86, .03))
        if amber:
            d = np.maximum(np.abs(u) - .06, np.maximum(.18 - v, v - .90))
            rgb = _mix(rgb, (60, 26, 0), inside(d))
        else:
            rgb = bar(rgb, .12, .92, .055)
    return Image.fromarray(np.dstack([rgb.clip(0, 255), alpha * 255]).astype(np.uint8), "RGBA")


def strip(r, frames, kind):
    """frame 0 at the lowest setting; 2 r px wide"""
    n, k = int(r * 2), 3 if r > 60 else 5
    out = Image.new("RGBA", (n, n * frames), (0, 0, 0, 0))

    def one(f):
        return _frame(r, SWEEP[kind] * (2 * f / (frames - 1) - 1), kind, k).resize((n, n), Image.LANCZOS)
    with ThreadPoolExecutor(4) as pool:                                                # numpy lets the threads overlap
        for f, im in enumerate(pool.map(one, range(frames))):
            out.paste(im, (0, f * n))
    return out
