"""How far each NHL 06/07 face texture sits from the game's mean face: best vertical shift and scale
(normalised cross-correlation of the brightness gradient between ears, rows of eyes to chin).

usage: face_align.py FACES_VIV MEAN.png OUT.tsv
"""
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(__file__))
import fsh  # noqa: E402
import viv  # noqa: E402

X0, X1, Y0, Y1 = 64, 192, 60, 190     # compared window (256 units): between the ears, brows to chin


def lum(img):
    a = np.asarray(img.convert("L").resize((256, 256), Image.BILINEAR), np.float32)
    return np.abs(np.diff(a, axis=0, prepend=a[:1]))   # vertical gradient: brows, eyes, nose, mouth


def window(g, dy, s):
    """The window of g after shifting by dy and scaling by s about the window's centre (vertically)."""
    cy = (Y0 + Y1) / 2
    ys = np.clip(np.round(cy + (np.arange(Y0, Y1) - cy) * s + dy).astype(int), 0, 255)
    return g[ys][:, X0:X1]


def best(g, ref):
    r = ref[Y0:Y1, X0:X1]
    r = (r - r.mean()) / (r.std() + 1e-6)
    top = (-2.0, 0, 1.0)
    for s in np.arange(0.85, 1.16, 0.03):
        for dy in range(-35, 36):
            w = window(g, dy, s)
            w = (w - w.mean()) / (w.std() + 1e-6)
            c = float((w * r).mean())
            if c > top[0]:
                top = (c, dy, round(float(s), 2))
    return top


def main():
    data = open(sys.argv[1], "rb").read()
    ref = lum(Image.open(sys.argv[2]))
    rows = []
    for name, off, size in viv.entries(data):
        if not (name.upper().startswith("FACE") and name.lower().endswith(".fsh") and len(name) == 12):
            continue
        bank = viv.unpack(data[off:off + size])
        e = list(fsh.entries(bank))
        g = lum(fsh.image(bank, e[0][1]))
        c, dy, s = best(g, ref)
        rows.append((int(name[4:8]), dy, s, round(c, 3)))
    with open(sys.argv[3], "w") as f:
        for r in rows:
            f.write("\t".join(map(str, r)) + "\n")
    dys = np.array([r[1] for r in rows])
    print(len(rows), "faces; shift histogram:", np.histogram(dys, bins=[-40, -25, -15, -8, -3, 3, 8, 15, 25, 40])[0])


if __name__ == "__main__":
    main()


def features(img):
    """Eye row and nose row (256 units) of an NHL 06/07 face: the closed eyes are near-black slits at
    x 85-105 and 150-170; the nostrils are the darkest row at x 116-140, 20-45 below the eyes. (The lip line
    is too faint in many textures to be found reliably.)"""
    a = np.asarray(img.convert("L").resize((256, 256), Image.BILINEAR), np.float32)
    rows = np.arange(55, 150)
    eye = (np.sort(a[55:150, 85:106], axis=1)[:, :4].mean(1) + np.sort(a[55:150, 150:171], axis=1)[:, :4].mean(1)) / 2
    ey = int(rows[np.argmin(np.convolve(eye, np.ones(3) / 3, mode="same"))])
    nrows = np.arange(ey + 20, min(ey + 46, 215))
    nose = np.sort(a[nrows][:, 116:141], axis=1)[:, :5].mean(1)
    ny = int(nrows[np.argmin(np.convolve(nose, np.ones(3) / 3, mode="same"))])
    return ey, ny


MEAN_EYE, MEAN_NOSE = 100, 132


def shift_scale(img):
    """(dy, s) of a face against the mean, from its eye and nose rows (see face07to04.landmarks)."""
    ey, ny = features(img)
    cy = (Y0 + Y1) / 2
    s = min(1.15, max(0.9, (ny - ey) / (MEAN_NOSE - MEAN_EYE)))
    dy = ey - (cy + (MEAN_EYE - cy) * s)
    return round(dy, 1), round(s, 3), ey, ny
