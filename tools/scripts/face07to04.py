"""NHL 06/07 face texture (FACEnnnn.fsh, 256x256, eyes and teeth as separate sprites) onto NHL 2004's face
layout (L<n>.fsh in FACEnnnn.viv, 128x128, eyes painted in). Prototype of FaceImport (v1.1).

usage: face07to04.py FACE07.png OUT.png [DEBUG.png]
Landmarks are set on the mean of all NHL 07 faces (NHL 06 has the same layout) and on the mean of NHL 2004's.
Each face sits a little differently on its texture (the shift varies by up to ~25 units vertically), so
its vertical shift and scale against the mean are measured first (face_align.best) and the landmarks
follow. A thin-plate spline maps 2004 positions to 07 positions; the 07 eyeballs are then set into the
(closed) eye openings under an almond mask.
"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, os.path.dirname(__file__))
import face_align  # noqa: E402

# (x, y) in NHL 2004 texture units (128) -> (x, y) on the mean NHL 07 face (256 units). FIXED: border
# anchors that stay where they are; all others follow the face's own shift and scale.
FIXED = [
    ((0, 0), (0, 0)), ((64, 0), (128, 0)), ((128, 0), (256, 0)),
    ((0, 128), (0, 218)), ((64, 128), (128, 218)), ((128, 128), (256, 218)),
    ((0, 64), (0, 108)), ((128, 64), (256, 108)),
]
MOVING = [
    ((64, 15), (128, 43)),                         # hairline
    ((64, 50), (128, 82)),                         # between the brows
    ((48.5, 58), (95, 100)), ((79.5, 58), (160, 100)),   # eyes
    ((64, 75), (128, 133)),                        # under the nose
    ((64, 91), (128, 155)),                        # mouth
    ((52, 91), (106, 155)), ((76, 91), (150, 155)),      # mouth corners
    ((64, 113), (128, 190)),                       # chin
    ((25, 70), (45, 112)), ((103, 70), (211, 112)),      # ears
    ((32, 40), (68, 64)), ((96, 40), (188, 64)),         # temples (hair edge)
    ((30, 92), (45, 150)), ((98, 92), (211, 150)),       # below the ears
]
EYES04 = [(48.5, 58), (79.5, 58)]
EYEBALLS07 = [(20, 245), (57, 245)]   # iris centres of the eyeball sprites (256 units), the same in every face
CY = (face_align.Y0 + face_align.Y1) / 2


def tps_fit(src, dst):
    """Thin-plate spline f with f(src[i]) = dst[i]; returns a function of (N, 2) points."""
    n = len(src)

    def U(r2):
        with np.errstate(divide="ignore", invalid="ignore"):
            v = r2 * np.log(r2)
        return np.nan_to_num(v)

    K = U(((src[:, None, :] - src[None, :, :]) ** 2).sum(-1))
    P = np.hstack([np.ones((n, 1)), src])
    A = np.zeros((n + 3, n + 3))
    A[:n, :n] = K
    A[:n, n:] = P
    A[n:, :n] = P.T
    b = np.zeros((n + 3, 2))
    b[:n] = dst
    w = np.linalg.solve(A, b)

    def f(pts):
        k = U(((pts[:, None, :] - src[None, :, :]) ** 2).sum(-1))
        return k @ w[:n] + np.hstack([np.ones((len(pts), 1)), pts]) @ w[n:]
    return f


def bilinear(img, xy):
    h, w, _ = img.shape
    x = np.clip(xy[:, 0], 0, w - 1.001)
    y = np.clip(xy[:, 1], 0, h - 1.001)
    x0, y0 = x.astype(int), y.astype(int)
    fx, fy = (x - x0)[:, None], (y - y0)[:, None]
    return (img[y0, x0] * (1 - fx) * (1 - fy) + img[y0, x0 + 1] * fx * (1 - fy)
            + img[y0 + 1, x0] * (1 - fx) * fy + img[y0 + 1, x0 + 1] * fx * fy)


def landmarks(dy=0.0, s=1.0):
    moved = [(a, (b[0], CY + (b[1] - CY) * s + dy)) for a, b in MOVING]
    pairs = FIXED + moved
    return np.array([p[0] for p in pairs], float), np.array([p[1] for p in pairs], float)


def convert(face07, dy=0.0, s=1.0, size=128, ss=4):
    face07 = face07.convert("RGB").resize((256, 256))
    src = np.asarray(face07, dtype=np.float32)
    f = tps_fit(*landmarks(dy, s))
    n = size * ss
    ys, xs = np.mgrid[0:n, 0:n]
    pts = np.stack([(xs.ravel() + 0.5) / ss, (ys.ravel() + 0.5) / ss], 1)
    out = bilinear(src, f(pts)).reshape(n, n, 3)
    big = Image.fromarray(np.clip(out, 0, 255).astype(np.uint8))
    for (ex, ey), (bx, by) in zip(EYES04, EYEBALLS07):
        r07 = 14
        side = int(r07 * ss)               # 28 units of 07 = 14 of 2004
        ball = face07.crop((bx - r07, by - r07, bx + r07, by + r07)).resize((side, side), Image.BICUBIC)
        mask = Image.new("L", (side, side), 0)
        c = side / 2
        w2, h2 = 4.6 * ss, 1.8 * ss        # half width / height of the opening (2004 units)
        ImageDraw.Draw(mask).ellipse((c - w2, c - h2, c + w2, c + h2), fill=255)
        mask = mask.filter(ImageFilter.GaussianBlur(ss * 0.6))
        big.paste(ball, (int(ex * ss - c), int(ey * ss - c)), mask)
    return big.resize((size, size), Image.LANCZOS)


MEAN07 = os.path.join(os.path.dirname(__file__), "..", "..", "work", "scratch", "face", "survey", "mean07.png")


def align(face07):
    _, dy, s = face_align.best(face_align.lum(face07), face_align.lum(Image.open(MEAN07)))
    return dy, s


def main():
    face07 = Image.open(sys.argv[1])
    dy, s = align(face07)
    out = convert(face07, dy, s)
    out.save(sys.argv[2])
    print("shift", dy, "scale", s)
    if len(sys.argv) > 3:
        sheet = Image.new("RGB", (384 * 2 + 8, 384), (30, 30, 30))
        sheet.paste(out.resize((384, 384), Image.NEAREST), (0, 0))
        sheet.paste(face07.convert("RGB").resize((384, 384)), (392, 0))
        sheet.save(sys.argv[3])


if __name__ == "__main__":
    main()
