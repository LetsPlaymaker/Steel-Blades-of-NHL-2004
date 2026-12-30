"""Prototype of LogoImport: NHL 2004's Anaheim logo places rebuilt with NHL 07's Ducks logo (2006/07).

Inputs (work/scratch/logos): t00/*.png (NHL 2004 arena textures of team_00, via fsh.py), tl/LOGO_LRG_ANA...png
(NHL 07 fe/tlogoapt.viv, logo RGBA 128), the base fe gifs. Port: src/SteelBlades.Core/Legacy/LogoImport.cs. Output: work/scratch/logos/proto/*.png + sheet.png
"""
import os
import numpy as np
from PIL import Image, ImageFilter

S = 'work/scratch/logos'
OUT = f'{S}/proto'
os.makedirs(OUT, exist_ok=True)


def trim(im):
    a = np.array(im)[..., 3]
    ys, xs = np.nonzero(a > 8)
    return im.crop((xs.min(), ys.min(), xs.max() + 1, ys.max() + 1))


LOGO = trim(Image.open(f'{S}/tl/LOGO_LRG_ANA.big_LOGO_LRG_ANA.fsh_1.png').convert('RGBA'))


def fit(im, w, h):
    s = min(w / im.width, h / im.height)
    return im.resize((max(1, round(im.width * s)), max(1, round(im.height * s))), Image.LANCZOS)


def paste_center(dst, im, cx, cy):
    dst.alpha_composite(im, (round(cx - im.width / 2), round(cy - im.height / 2)))


# --- ice centre (L256): 04 ring kept, the inside cleared, 07's logo at the width it has on 07's ice --------
ice04 = Image.open(f'{S}/t00/ilogo_000.fsh_L256.png').convert('RGBA')
bg = np.array(ice04)[0, 0, :3]
C04, R04 = (127.97, 127.25), 79.24
out = np.array(ice04)
yy, xx = np.mgrid[0:256, 0:256]
o = out.astype(int)
bluish = (o[..., 2] - o[..., 0] > 25) & (o[..., 2] - o[..., 1] > 25)
out[(np.hypot(xx - C04[0], yy - C04[1]) < R04 + 1.5) & ~bluish, :3] = bg
res = Image.fromarray(out)
# NHL 07's ice: wordmark 600 of the blue circle's 2 x 330 px -> 0.91 of the circle's diameter
paste_center(res, fit(LOGO, 2 * R04 * 0.91, 2 * R04 * 0.6), C04[0], C04[1])
res.save(f'{OUT}/L256.png')

# --- small round textures: LOGO (badge), SPOT, PUKT/PUKB ------------------------------------------
def disc(path, name, r_in, scale, keep_ring=True, fill=(255, 255, 255)):
    im = Image.open(path).convert('RGBA')
    a = np.array(im).astype(float)
    h, w = a.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w]
    d = np.hypot(xx - (w - 1) / 2, yy - (h - 1) / 2)
    a[d < r_in, :3] = fill
    res = Image.fromarray(a.astype(np.uint8))
    lg = fit(LOGO, r_in * 2 * scale, r_in * 2 * scale)
    paste_center(res, lg, w / 2, h / 2)
    res.save(f'{OUT}/{name}.png')
    return res


disc(f'{S}/t00/logo_000.fsh_LOGO.png', 'LOGO', 27, 0.95)
disc(f'{S}/t00/spot_000.fsh_SPOT.png', 'SPOT', 31, 0.95)
disc(f'{S}/t00/PUCK_000.fsh_PUKT.png', 'PUKT', 24, 0.92)
disc(f'{S}/t00/PUCK_000.fsh_PUKB.png', 'PUKB', 24, 0.92)

# --- plaque 512x64 ---------------------------------------------------------------------------------
pl = Image.open(f'{S}/t00/plaq_000.fsh_PLAQ.png').convert('RGBA')
a = np.array(pl).astype(float)
a[4:60, 4:508, :3] = np.array(pl)[30, 250, :3] if False else a[6, 256, :3]
pl = Image.fromarray(a.astype(np.uint8))
paste_center(pl, fit(LOGO, 220, 56), 256, 32)
paste_center(pl, fit(LOGO, 110, 40), 64, 32)
paste_center(pl, fit(LOGO, 110, 40), 448, 32)
pl.save(f'{OUT}/PLAQ.png')

# --- front-end tiles -------------------------------------------------------------------------------
FE = 'work/base/fe/nhl/images2/logos'
DUCKS = (0, 0, 0)          # strip colour 2006/07 (black); text stays white


def ice_bg(w, h, seed=7):
    """Plain ice like NHL 2004's tiles: bluish grey with soft mottling (fixed seed)."""
    rng = np.random.default_rng(seed)
    n = Image.fromarray((rng.normal(128, 40, (h, w))).clip(0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(2.5))
    m = (np.array(n).astype(float) - 128) / 40
    tint = np.array([198, 205, 216], float)
    p = np.zeros((h, w, 4))
    p[..., :3] = np.clip(tint + m[..., None] * 9, 0, 255)
    p[..., 3] = 255
    return Image.fromarray(p.astype(np.uint8))


def tile(name, strip_rows=None, logo_box=None, watermark=True):
    src = Image.open(f'{FE}/{name}.gif').convert('RGBA')
    a = np.array(src).astype(float)
    h, w = a.shape[:2]
    rgb = a[..., :3]
    # frame / outside: black or white or transparent pixels along the edge stay; the inside is rebuilt
    ice = np.array(ice_bg(w, h)).astype(float)
    res = ice.copy()
    res[..., 3] = a[..., 3]
    # keep the frame (near-black or white pixels within 3 px of the border hull) and transparent outside
    yy, xx = np.mgrid[0:h, 0:w]
    border = np.zeros((h, w), bool)
    opaque = a[..., 3] > 0
    for dy in (-3, -2, -1, 0, 1, 2, 3):
        for dx in (-3, -2, -1, 0, 1, 2, 3):
            sh = np.roll(np.roll(~opaque, dy, 0), dx, 1)
            border |= sh
    border |= (yy < 3) | (yy >= h - 3) | (xx < 3) | (xx >= w - 3)
    keep = border & opaque & ((rgb.max(2) < 70) | (rgb.min(2) > 225))
    res[keep] = a[keep]
    if strip_rows is not None:
        # the strip: the team colour (here green) and the white city name on it, recoloured
        green = (rgb[..., 1] - rgb[..., 0] > 15) & (yy >= strip_rows[0])
        ys, xs = np.nonzero(green)
        strip = np.zeros((h, w), bool)
        for y in range(ys.min(), ys.max() + 1):
            row = xs[ys == y]
            if len(row): strip[y, row.min():row.max() + 1] = True
        strip &= opaque
        white = rgb.min(2) > 150
        res[strip & ~white, :3] = DUCKS
        res[strip & ~white, 3] = 255
        res[strip & white] = a[strip & white]
        keep |= strip
    out = Image.fromarray(res.astype(np.uint8))
    x0, y0, x1, y1 = logo_box
    if watermark:
        wm = fit(LOGO, (x1 - x0) * 1.5, (y1 - y0) * 1.5)
        wa = np.array(wm).astype(float)
        wa[..., 3] *= 0.16
        wm = Image.fromarray(wa.astype(np.uint8))
        layer = Image.new('RGBA', out.size, (0, 0, 0, 0))
        paste_center(layer, wm, (x0 + x1) / 2 + 8, (y0 + y1) / 2 - 4)
        la = np.array(layer)
        la[~(opaque & ~keep)] = 0
        if strip_rows is not None:
            la[keep] = 0
        out.alpha_composite(Image.fromarray(la))
    lg = fit(LOGO, x1 - x0, y1 - y0)
    shadow = Image.new('RGBA', lg.size, (0, 0, 0, 0))
    sa = np.array(lg).astype(float)
    sa[..., :3] = 0
    sa[..., 3] *= 0.45
    shadow = Image.fromarray(sa.astype(np.uint8)).filter(ImageFilter.GaussianBlur(1.2))
    paste_center(out, shadow, (x0 + x1) / 2 + 2, (y0 + y1) / 2 + 2)
    paste_center(out, lg, (x0 + x1) / 2, (y0 + y1) / 2)
    out.save(f'{OUT}/{name}.png')
    return out


tile('logo00', strip_rows=(76, 92), logo_box=(10, 6, 114, 72))
tile('pog00', logo_box=(6, 4, 56, 34))
tile('mini00', logo_box=(4, 3, 36, 23), watermark=False)
d = Image.open(f'{FE}/draft00.gif').convert('RGBA')
dd = Image.new('RGBA', d.size, (255, 255, 255, 255))
paste_center(dd, fit(LOGO, 19, 19), 10, 10)
dd.save(f'{OUT}/draft00.png')

# --- sheet: before / after -------------------------------------------------------------------------
pairs = [('t00/ilogo_000.fsh_L256', 'L256'), ('t00/logo_000.fsh_LOGO', 'LOGO'), ('t00/spot_000.fsh_SPOT', 'SPOT'),
         ('t00/PUCK_000.fsh_PUKT', 'PUKT'), ('t00/plaq_000.fsh_PLAQ', 'PLAQ')]
W = Image.new('RGBA', (1100, 720), (120, 120, 120, 255))
y = 0
x = 0
for b, n in pairs[:4]:
    bi = Image.open(f'{S}/{b}.png').convert('RGBA')
    ai = Image.open(f'{OUT}/{n}.png').convert('RGBA')
    if bi.width < 100:
        bi, ai = bi.resize((128, 128), Image.NEAREST), ai.resize((128, 128), Image.NEAREST)
    W.alpha_composite(bi, (x, y))
    W.alpha_composite(ai, (x, y + bi.height + 4))
    x += bi.width + 8
bi = Image.open(f'{S}/t00/plaq_000.fsh_PLAQ.png').convert('RGBA')
ai = Image.open(f'{OUT}/PLAQ.png').convert('RGBA')
W.alpha_composite(bi, (0, 530))
W.alpha_composite(ai, (0, 600))
x = 560
for n in ('logo00', 'pog00', 'mini00', 'draft00'):
    bi = Image.open(f'{FE}/{n}.gif').convert('RGBA')
    ai = Image.open(f'{OUT}/{n}.png').convert('RGBA')
    f = 2
    W.alpha_composite(bi.resize((bi.width * f, bi.height * f), Image.NEAREST), (x, 300))
    W.alpha_composite(ai.resize((ai.width * f, ai.height * f), Image.NEAREST), (x, 300 + bi.height * f + 6))
    x += bi.width * f + 10
W.save(f'{OUT}/sheet.png')
print('ok')
