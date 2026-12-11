"""Draws the Christmas (Limited) theme's banner decorations: data/xmas/*.png (0.11.0).

All drawn here with cairo, nothing downloaded: crystal snowflakes (four turns of a six-armed flake), soft flakes,
light bulbs and their glows in five colours, bokeh lights, twinkle stars, a holly sprig, the snow cap with icicles that
lies on the banner and a candy-cane stripe. ui.cpp draws them (xmas::); without the folder it
falls back to its plain rectangles.

usage: python tools/gen_xmas_sprites.py   (pip install cairocffi)
"""
import math
import os
import random

import cairocffi as cairo

OUT = os.path.join(os.path.dirname(__file__), '..', 'data', 'xmas')

BULBS = {  # name: (glass, highlight, glow)
    'red': ((0.93, 0.13, 0.17), (1.0, 0.62, 0.60), (1.0, 0.22, 0.20)),
    'green': ((0.12, 0.78, 0.36), (0.66, 1.0, 0.74), (0.20, 0.95, 0.42)),
    'gold': ((1.0, 0.76, 0.18), (1.0, 0.95, 0.70), (1.0, 0.80, 0.30)),
    'blue': ((0.20, 0.52, 1.0), (0.70, 0.85, 1.0), (0.30, 0.60, 1.0)),
    'white': ((0.95, 0.96, 1.0), (1.0, 1.0, 1.0), (0.90, 0.94, 1.0)),
}


def surface(w, h):
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h)
    return s, cairo.Context(s)


def save(s, name):
    os.makedirs(OUT, exist_ok=True)
    s.write_to_png(os.path.join(OUT, name + '.png'))


def radial(ctx, cx, cy, r, stops):
    g = cairo.RadialGradient(cx, cy, 0, cx, cy, r)
    for off, (cr, cg, cb), a in stops:
        g.add_color_stop_rgba(off, cr, cg, cb, a)
    return g


def flake_crystal(angle, name):
    size = 48
    s, c = surface(size, size)
    cx = cy = size / 2
    # a faint halo, so the flake reads against the bright logo too
    c.set_source(radial(c, cx, cy, size / 2, [(0, (0.85, 0.92, 1), 0.28), (1, (0.85, 0.92, 1), 0)]))
    c.paint()
    c.set_line_cap(cairo.LINE_CAP_ROUND)
    c.translate(cx, cy)
    c.rotate(angle)
    for k in range(6):
        c.save()
        c.rotate(k * math.pi / 3)
        c.set_source_rgba(1, 1, 1, 0.97)
        c.set_line_width(2.6)
        c.move_to(0, 0)
        c.line_to(0, -19)
        c.stroke()
        c.set_line_width(2.0)
        for at, ln in ((-8, 6.5), (-13.5, 4.5)):
            for side in (-1, 1):
                c.move_to(0, at)
                c.line_to(side * ln * 0.80, at - ln * 0.62)
                c.stroke()
        c.restore()
    c.set_source_rgba(1, 1, 1, 1)
    c.arc(0, 0, 2.6, 0, 2 * math.pi)
    c.fill()
    save(s, name)


def soft_dot(name, r=(1, 1, 1)):
    size = 24
    s, c = surface(size, size)
    c.set_source(radial(c, size / 2, size / 2, size / 2,
                        [(0, r, 1.0), (0.35, r, 0.9), (0.7, r, 0.25), (1, r, 0)]))
    c.paint()
    save(s, name)


def bulb(name, glass, hi):
    w, h = 28, 44
    s, c = surface(w, h)
    # socket
    c.set_source_rgba(0.13, 0.30, 0.16, 1)
    c.rectangle(w / 2 - 5, 1, 10, 9)
    c.fill()
    c.set_source_rgba(0.35, 0.55, 0.36, 1)
    c.rectangle(w / 2 - 5, 1, 3, 9)
    c.fill()
    # glass: a rounded drop
    cx = w / 2
    c.move_to(cx - 6, 10)
    c.curve_to(cx - 13, 18, cx - 12, 36, cx, 42)
    c.curve_to(cx + 12, 36, cx + 13, 18, cx + 6, 10)
    c.close_path()
    g = cairo.LinearGradient(cx - 10, 0, cx + 10, 0)
    g.add_color_stop_rgba(0, *[v * 0.70 for v in glass], 1)
    g.add_color_stop_rgba(0.45, *glass, 1)
    g.add_color_stop_rgba(1, *[v * 0.55 for v in glass], 1)
    c.set_source(g)
    c.fill_preserve()
    c.set_source_rgba(0, 0, 0, 0.25)
    c.set_line_width(1)
    c.stroke()
    # a shine
    c.set_source(radial(c, cx - 3.5, 20, 7, [(0, hi, 0.95), (1, hi, 0)]))
    c.arc(cx - 3.5, 20, 7, 0, 2 * math.pi)
    c.fill()
    save(s, name)


def glow(name, col):
    size = 96
    s, c = surface(size, size)
    c.set_source(radial(c, size / 2, size / 2, size / 2,
                        [(0, col, 0.85), (0.18, col, 0.55), (0.5, col, 0.16), (1, col, 0)]))
    c.paint()
    save(s, name)


def bokeh(name, col):
    size = 160
    s, c = surface(size, size)
    r = size / 2
    c.set_source(radial(c, r, r, r, [(0, col, 0.42), (0.55, col, 0.36), (0.82, col, 0.30), (0.95, col, 0.08), (1, col, 0)]))
    c.paint()
    save(s, name)


def star(name):
    size = 48
    s, c = surface(size, size)
    cx = cy = size / 2
    c.set_source(radial(c, cx, cy, size / 2, [(0, (1, 0.95, 0.75), 0.55), (0.4, (1, 0.9, 0.6), 0.12), (1, (1, 0.9, 0.6), 0)]))
    c.paint()
    c.set_source_rgba(1, 0.98, 0.88, 1)
    for ang, ln, wd in ((0, 21, 2.6), (math.pi / 2, 21, 2.6), (math.pi / 4, 10, 1.8), (-math.pi / 4, 10, 1.8)):
        c.save()
        c.translate(cx, cy)
        c.rotate(ang)
        c.move_to(-ln, 0)
        c.curve_to(-wd, -wd, -wd, -wd, 0, -wd * 0.0)
        c.curve_to(-wd, wd, -wd, wd, -ln, 0)
        c.move_to(ln, 0)
        c.curve_to(wd, -wd, wd, -wd, 0, 0)
        c.curve_to(wd, wd, wd, wd, ln, 0)
        c.fill()
        c.restore()
    c.arc(cx, cy, 2.4, 0, 2 * math.pi)
    c.fill()
    save(s, name)


def leaf(c, x, y, ang, ln, wd):
    """A holly leaf: spiky edges, a vein."""
    c.save()
    c.translate(x, y)
    c.rotate(ang)
    n = 4
    pts_top, pts_bot = [], []
    for i in range(n + 1):
        t = i / n
        xx = t * ln
        bulge = math.sin(t * math.pi) * wd
        pts_top.append((xx, -bulge))
        pts_bot.append((xx, bulge))
    c.move_to(0, 0)
    for i in range(1, n + 1):  # top edge: scallops between spikes
        px, py = pts_top[i - 1]
        qx, qy = pts_top[i]
        mx, my = (px + qx) / 2, (py + qy) / 2 + wd * 0.35
        c.curve_to(mx, my, mx, my, qx, qy)
    for i in range(n - 1, -1, -1):
        px, py = pts_bot[i + 1]
        qx, qy = pts_bot[i]
        mx, my = (px + qx) / 2, (py + qy) / 2 - wd * 0.35
        c.curve_to(mx, my, mx, my, qx, qy)
    c.close_path()
    g = cairo.LinearGradient(0, -wd, 0, wd)
    g.add_color_stop_rgb(0, 0.16, 0.62, 0.28)
    g.add_color_stop_rgb(1, 0.05, 0.34, 0.14)
    c.set_source(g)
    c.fill_preserve()
    c.set_source_rgba(0.02, 0.18, 0.07, 0.8)
    c.set_line_width(1.2)
    c.stroke()
    c.set_source_rgba(0.55, 0.85, 0.55, 0.55)
    c.set_line_width(1.1)
    c.move_to(2, 0)
    c.line_to(ln - 3, 0)
    c.stroke()
    c.restore()


def berry(c, x, y, r):
    c.set_source(radial(c, x - r * 0.3, y - r * 0.35, r * 1.2,
                        [(0, (1, 0.55, 0.5), 1), (0.35, (0.9, 0.08, 0.12), 1), (1, (0.45, 0.0, 0.04), 1)]))
    c.arc(x, y, r, 0, 2 * math.pi)
    c.fill()
    c.set_source_rgba(1, 1, 1, 0.85)
    c.arc(x - r * 0.35, y - r * 0.38, r * 0.24, 0, 2 * math.pi)
    c.fill()


def holly(name, flip=False):
    w, h = 144, 96
    s, c = surface(w, h)
    if flip:
        c.translate(w, 0)
        c.scale(-1, 1)
    leaf(c, 54, 34, math.radians(200), 50, 13)
    leaf(c, 58, 38, math.radians(-25), 54, 14)
    leaf(c, 56, 40, math.radians(95), 40, 11)
    berry(c, 54, 37, 8)
    berry(c, 66, 33, 7)
    berry(c, 61, 47, 7)
    save(s, name)


def snowcap(name):
    w, h = 1024, 56
    s, c = surface(w, h)
    rnd = random.Random(25)
    base = 13
    # the drift: a wavy lower edge
    c.move_to(0, 0)
    c.line_to(w, 0)
    x = w
    pts = []
    while x > 0:
        pts.append((x, base + rnd.uniform(-3, 5)))
        x -= rnd.uniform(26, 60)
    pts.append((0, base + 2))
    c.line_to(*pts[0])
    for i in range(1, len(pts)):
        (ax, ay), (bx, by) = pts[i - 1], pts[i]
        mx = (ax + bx) / 2
        c.curve_to(mx, ay + 5, mx, by + 5, bx, by)
    c.close_path()
    g = cairo.LinearGradient(0, 0, 0, base + 8)
    g.add_color_stop_rgb(0, 1, 1, 1)
    g.add_color_stop_rgb(0.7, 0.93, 0.96, 1)
    g.add_color_stop_rgb(1, 0.78, 0.86, 0.98)
    c.set_source(g)
    c.fill()
    # icicles: short, uneven, glassy, kept clear of the middle (the logo)
    x = 8
    while x < w - 8:
        mid = abs(x - w / 2) < w * 0.24
        ln = rnd.uniform(5, 10) if mid else rnd.uniform(9, 40)
        wd = rnd.uniform(3.5, 7)
        top = base + 2
        c.move_to(x - wd / 2, top)
        c.curve_to(x - wd / 3, top + ln * 0.5, x - 0.8, top + ln * 0.9, x, top + ln)
        c.curve_to(x + 0.8, top + ln * 0.9, x + wd / 3, top + ln * 0.5, x + wd / 2, top)
        c.close_path()
        g = cairo.LinearGradient(x - wd / 2, 0, x + wd / 2, 0)
        g.add_color_stop_rgba(0, 0.72, 0.86, 1, 0.80)
        g.add_color_stop_rgba(0.4, 1, 1, 1, 0.95)
        g.add_color_stop_rgba(1, 0.62, 0.80, 1, 0.75)
        c.set_source(g)
        c.fill()
        x += rnd.uniform(14, 34)
    # sparkle on the snow
    for _ in range(70):
        sx, sy = rnd.uniform(0, w), rnd.uniform(2, base - 2)
        c.set_source_rgba(1, 1, 1, rnd.uniform(0.6, 1))
        c.arc(sx, sy, rnd.uniform(0.6, 1.3), 0, 2 * math.pi)
        c.fill()
        c.set_source_rgba(0.6, 0.75, 1, 0.45)
        c.arc(sx + 1.5, sy + 1, 0.8, 0, 2 * math.pi)
        c.fill()
    save(s, name)


def stripe(name):
    w, h = 512, 12
    s, c = surface(w, h)
    c.set_source_rgb(1, 1, 1)
    c.paint()
    c.set_source_rgb(0.86, 0.08, 0.14)
    step = 18
    for x in range(-step * 2, w + step * 2, step):
        c.move_to(x, h)
        c.line_to(x + 9, h)
        c.line_to(x + 9 + h, 0)
        c.line_to(x + h, 0)
        c.close_path()
        c.fill()
    g = cairo.LinearGradient(0, 0, 0, h)
    g.add_color_stop_rgba(0, 1, 1, 1, 0.35)
    g.add_color_stop_rgba(0.5, 1, 1, 1, 0)
    g.add_color_stop_rgba(1, 0, 0, 0, 0.30)
    c.set_source(g)
    c.paint()
    save(s, name)


def main():
    for i in range(4):
        flake_crystal(i * math.pi / 12, 'flake_%d' % i)  # 0, 15, 30, 45 degrees of a 60-degree turn
    soft_dot('dot')
    for n, (glass, hi, gl) in BULBS.items():
        bulb('bulb_' + n, glass, hi)
        glow('glow_' + n, gl)
    bokeh('bokeh_red', (1.0, 0.30, 0.32))
    bokeh('bokeh_gold', (1.0, 0.80, 0.40))
    bokeh('bokeh_green', (0.35, 1.0, 0.55))
    star('star')
    holly('holly_left')
    holly('holly_right', flip=True)
    snowcap('snowcap')
    stripe('stripe')
    print('written to', os.path.normpath(OUT))


if __name__ == '__main__':
    main()
