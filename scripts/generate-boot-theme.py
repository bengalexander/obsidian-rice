#!/usr/bin/env python3
"""Obsidian rice — generate the custom Plymouth boot theme assets.

Outputs (into assets/boot/obsidian/):
  background.png        1920x1200 monochrome topographic background (calm centre)
  logo.png              authentic Debian 13 swirl wordmark, recoloured #f5f5f5
  caption.png           tracked monospace caption "GNU/LINUX 13 · TRIXIE"
  throbber-00..23.png   subtle rotating monochrome arc (24 frames @16fps)
  obsidian.plymouth     Plymouth theme descriptor
  obsidian.script       Plymouth script theme

Requires python3-pil + python3-opencv/numpy (both installed by the rice).
"""
import os
import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
OUT = os.path.join(REPO, 'assets', 'boot', 'obsidian')
WALLPAPER = os.path.join(REPO, 'assets', 'wallpapers', 'obsidian-topo-sparse.png')
DEBIAN_LOGO = '/usr/share/plymouth/themes/ceratopsian/logo.png'
MONO_FONT = '/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-Regular.ttf'

W, H = 1920, 1200
BG = (8, 8, 8)
FG = (245, 245, 245)
MUTED = (160, 160, 160)


def make_background():
    img = cv2.imread(WALLPAPER)
    img = cv2.resize(img, (W, H), interpolation=cv2.INTER_AREA).astype(np.float32)

    # Slightly dim the contours so the centre emblem remains dominant.
    img = img * 0.74
    img = np.maximum(img, np.array(BG, dtype=np.float32))

    # Radial darkening around the emblem (dark centre, contours visible at edges).
    ys, xs = np.mgrid[0:H, 0:W].astype(np.float32)
    cx, cy = W * 0.5, H * 0.44
    r = np.sqrt(((xs - cx) / 520.0) ** 2 + ((ys - cy) / 360.0) ** 2)
    dark = np.clip(1.0 - 0.62 * np.exp(-r ** 2 * 1.4), 0.0, 1.0)
    # Also fade very top/bottom gently toward base black
    edge_y = np.clip(1.0 - 0.35 * np.exp(-((ys - 120) / 190.0) ** 2), 0.0, 1.0)
    img = img * dark[..., None] * edge_y[..., None]
    img = np.clip(img + 0.5, 0, 255).astype(np.uint8)
    cv2.imwrite(os.path.join(OUT, 'background.png'), img, [cv2.IMWRITE_PNG_COMPRESSION, 9])
    return img


def make_logo():
    src = cv2.imread(DEBIAN_LOGO, cv2.IMREAD_UNCHANGED)
    if src is None:
        raise SystemExit(f'Debian logo not found at {DEBIAN_LOGO}')
    if src.dtype == np.uint16:
        src = (src / 257).astype(np.uint8)
    src = cv2.cvtColor(src, cv2.COLOR_BGRA2RGBA)
    alpha = src[..., 3]
    # Recolour to Obsidian text.primary, preserving the original alpha shape.
    out = np.zeros_like(src)
    out[..., 0] = FG[0]
    out[..., 1] = FG[1]
    out[..., 2] = FG[2]
    out[..., 3] = alpha
    pil = Image.fromarray(out, 'RGBA')
    target_w = 320
    target_h = round(pil.height * target_w / pil.width)
    pil = pil.resize((target_w, target_h), Image.LANCZOS)
    pil.save(os.path.join(OUT, 'logo.png'))
    return pil


def make_caption():
    text = 'GNU/LINUX 13  ·  TRIXIE'
    font = ImageFont.truetype(MONO_FONT, 15)
    spacing = 4
    widths = [font.getlength(ch) for ch in text]
    total_w = int(sum(widths) + spacing * (len(text) - 1)) + 8
    ascent, descent = font.getmetrics()
    total_h = ascent + descent + 8
    img = Image.new('RGBA', (total_w, total_h), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    x = 4
    for ch, cw in zip(text, widths):
        draw.text((x, 4), ch, font=font, fill=(MUTED[0], MUTED[1], MUTED[2], 225))
        x += cw + spacing
    img.save(os.path.join(OUT, 'caption.png'))
    return img


def make_throbber():
    frames = 24
    size = 28
    ss = 8
    big = size * ss
    cx = cy = big / 2
    r = big * 0.36
    for i in range(frames):
        canvas = np.zeros((big, big, 4), dtype=np.uint8)
        # faint full ring
        cv2.circle(canvas, (int(cx), int(cy)), int(r), (245, 245, 245, 50), int(2.2 * ss), cv2.LINE_AA)
        start = (360.0 * i / frames - 90.0)
        end = start + 105.0
        cv2.ellipse(canvas, (int(cx), int(cy)), (int(r), int(r)), 0, start, end,
                    (245, 245, 245, 235), int(2.2 * ss), cv2.LINE_AA)
        # ellipse takes BGR(A) order in cv2: our values are greys, so fine
        small = cv2.resize(canvas, (size, size), interpolation=cv2.INTER_AREA)
        cv2.imwrite(os.path.join(OUT, f'throbber-{i}.png'), small)
    return frames


def make_script():
    plymouth = """[Plymouth Theme]
Name=Obsidian
Description=Monochrome topographic boot screen
ModuleName=script

[script]
ImageDir=/usr/share/plymouth/themes/obsidian
ScriptFile=/usr/share/plymouth/themes/obsidian/obsidian.script
"""
    open(os.path.join(OUT, 'obsidian.plymouth'), 'w').write(plymouth)

    script = """# Obsidian — monochrome topographic Plymouth splash
# Background: sparse contour art; centre: Debian 13 logo + caption + rotating ring.

wx = Window.GetX();
wy = Window.GetY();
ww = Window.GetWidth();
wh = Window.GetHeight();

# ---- background (scale to cover the screen) -------------------------------
bg = Image("background.png");
screen_ratio = ww / wh;
bg_ratio = bg.GetWidth() / bg.GetHeight();
if (screen_ratio > bg_ratio) {
    s = ww / bg.GetWidth();
} else {
    s = wh / bg.GetHeight();
}
bg = bg.Scale(Math.Int(bg.GetWidth() * s), Math.Int(bg.GetHeight() * s));
bg_sprite = Sprite(bg);
bg_sprite.SetPosition(wx + (ww - bg.GetWidth()) / 2, wy + (wh - bg.GetHeight()) / 2, -10000);

# ---- Debian 13 wordmark ----------------------------------------------------
logo = Image("logo.png");
logo_scale = Math.Min(ww * 0.25 / logo.GetWidth(), wh * 0.16 / logo.GetHeight());
if (logo_scale > 1.6) logo_scale = 1.6;
lw = logo.GetWidth() * logo_scale;
lh = logo.GetHeight() * logo_scale;
logo = logo.Scale(Math.Int(lw), Math.Int(lh));
logo_x = wx + (ww - lw) / 2;
logo_y = wy + wh * 0.43 - lh / 2;
logo_sprite = Sprite(logo);
logo_sprite.SetPosition(logo_x, logo_y, -100);

# ---- caption ---------------------------------------------------------------
cap = Image("caption.png");
cap_x = wx + (ww - cap.GetWidth()) / 2;
cap_y = logo_y + lh + 24;
cap_sprite = Sprite(cap);
cap_sprite.SetPosition(cap_x, cap_y, -100);

# ---- rotating ring throbber ------------------------------------------------
frames = [];
for (i = 0; i < 24; i++) {
    frames[i] = Image("throbber-" + i + ".png");
}
ring_x = wx + (ww - frames[0].GetWidth()) / 2;
ring_y = cap_y + cap.GetHeight() + 40;
ring_sprite = Sprite(frames[0]);
ring_sprite.SetPosition(ring_x, ring_y, -100);

global.frame = 0;
global.refresh_iter = 0;
fun refresh_callback() {
    global.refresh_iter = (global.refresh_iter + 1) % 3;
    if (global.refresh_iter == 0) {
        global.frame = (global.frame + 1) % 24;
        ring_sprite.SetImage(frames[global.frame]);
    }
}
Plymouth.SetRefreshFunction(refresh_callback);
"""
    open(os.path.join(OUT, 'obsidian.script'), 'w').write(script)


def main():
    os.makedirs(OUT, exist_ok=True)
    bg = make_background()
    logo = make_logo()
    caption = make_caption()
    make_throbber()
    make_script()

    # Preview composite at half resolution for review.
    prev = bg.copy()
    lw = min(int(W * 0.25), int(logo.width * 1.6))
    lh = round(logo.height * lw / logo.width)
    lsmall = logo.resize((lw, lh), Image.LANCZOS)
    lx = (W - lw) // 2
    ly = int(H * 0.43 - lh / 2)
    lay = lsmall.split()[3]
    prev_pil = Image.fromarray(cv2.cvtColor(prev, cv2.COLOR_BGR2RGB)).convert('RGBA')
    prev_pil.alpha_composite(lsmall, (lx, ly))
    cx = (W - caption.width) // 2
    cy = ly + lh + 24
    prev_pil.alpha_composite(caption, (cx, cy))
    ring = Image.open(os.path.join(OUT, 'throbber-0.png'))
    prev_pil.alpha_composite(ring, ((W - ring.width) // 2, cy + caption.height + 40))
    preview = prev_pil.convert('RGB').resize((960, 600), Image.LANCZOS)
    preview.save(os.path.join(REPO, 'assets', 'boot', 'preview.png'))
    print('boot theme assets written to', OUT)


if __name__ == '__main__':
    main()
