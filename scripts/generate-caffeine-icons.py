#!/usr/bin/env python3
"""Generate the Obsidian caffeine cup icons (light & dark variants).

Outputs 64x64 RGBA PNGs that are loaded directly via Gio.FileIcon so they do
not depend on the hicolor icon theme's (limited) symbolic directory list.
"""
import os
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
OUT = os.path.join(REPO, 'extensions', 'obsidian@local.whale', 'icons')
SIZE = 64
SS = 8


def draw_cup(color):
    s = SIZE * SS
    img = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    c = (color[0], color[1], color[2], 255)
    u = s / 64.0

    def box(x1, y1, x2, y2):
        return [x1 * u, y1 * u, x2 * u, y2 * u]

    # Cup body (rounded), handle ring, saucer, steam
    d.rounded_rectangle(box(8, 23, 43, 51), radius=7 * u, fill=c)
    # hollow the cup interior slightly? keep solid silhouette for clarity at 16px
    # handle: ring on the right
    d.ellipse(box(38, 27, 56, 45), outline=c, width=int(4.5 * u))
    # saucer
    d.rounded_rectangle(box(5, 54, 51, 59), radius=2.5 * u, fill=c)
    # steam: three rounded vertical wisps
    for x, y1, y2 in ((17, 8, 19), (26, 5, 19), (35, 9, 19)):
        d.rounded_rectangle(box(x, y1, x + 3.2, y2), radius=1.6 * u, fill=c)
    return img.resize((SIZE, SIZE), Image.LANCZOS)


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, color in (('light', (245, 245, 245)), ('dark', (17, 17, 17))):
        img = draw_cup(color)
        path = os.path.join(OUT, f'obsidian-caffeine-{name}.png')
        img.save(path)
        print('wrote', path)


if __name__ == '__main__':
    main()
