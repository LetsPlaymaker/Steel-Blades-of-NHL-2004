"""Learn how NHL 2004 renders its jersey previews (fe/nhl/images2/torfs/torfTTTV.jpg, 216x128) from the
TORS texture of uniTTTV.viv, so previews for imported jerseys look like the originals.

For each preview pixel inside the jersey: the TORS texel it shows and a per-channel linear fit
(preview = a * texel + b) over all 273 existing pairs. Outside the jersey: the common background.

usage: torf_map.py OUT_DIR      writes torfmap.bin (used by the launcher) and check images
torfmap.bin: "TORF", u16 width, u16 height, u32 count, then per jersey pixel
  u16 y, u16 x, u16 texel y, u16 texel x (TORS 512x512), 3 f32 a, 3 f32 b (R, G, B).
It holds no picture data: the launcher takes the background from the player's own previews.
"""
import glob
import os
import re
import struct
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(__file__))
import fsh  # noqa: E402
import viv  # noqa: E402

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
BASE = os.path.join(ROOT, "work", "base")
# The previews show variants 0 and 1 swapped (torfTTT0 is uniTTT1, the dark home jersey).
SWAP = {"0": "1", "1": "0"}
S = 128  # texel grid for the search (TORS is 512x512)


def tors(d, e, name):
    o, s = e[name]
    inner = d[o:o + s]
    n, oo, ss = [x for x in viv.entries(inner) if x[0].startswith("uni")][0]
    bank = viv.unpack(inner[oo:oo + ss])
    off = [x for x in fsh.entries(bank) if x[0] == "TORS"][0][1]
    return fsh.image(bank, off).convert("RGB")


def main():
    out = sys.argv[1]
    d = open(os.path.join(BASE, "gamedata", "jerseys.viv"), "rb").read()
    e = {n: (o, s) for n, o, s in viv.entries(d)}
    pairs = []
    for f in sorted(glob.glob(os.path.join(BASE, "fe", "nhl", "images2", "torfs", "torf*.jpg"))):
        tid = re.search(r"torf(\d{4})\.jpg", f)[1]
        uid = tid[:3] + SWAP.get(tid[3], tid[3])
        if f"uni{uid}.viv" in e:
            pairs.append((np.asarray(Image.open(f).convert("RGB"), np.float32), tors(d, e, f"uni{uid}.viv")))
    print("pairs", len(pairs))
    P = np.stack([p for p, _ in pairs])                       # N,128,216,3
    T = np.stack([np.asarray(t.resize((S, S), Image.BOX), np.float32) for _, t in pairs])  # N,S,S,3
    Tfull = np.stack([np.asarray(t, np.float32) for _, t in pairs])  # N,512,512,3
    N = len(pairs)
    sd = P.std(0).mean(2)
    mask = sd >= 8
    bg = np.median(P, 0)
    ys, xs = np.nonzero(mask)
    print("jersey pixels", len(ys))
    # correlation over all three channels jointly
    pv = P[:, ys, xs, :].transpose(1, 0, 2).reshape(len(ys), N * 3)
    tv = T.reshape(N, S * S, 3).transpose(1, 0, 2).reshape(S * S, N * 3)
    pv = pv - pv.mean(1, keepdims=True); pv /= np.linalg.norm(pv, axis=1, keepdims=True) + 1e-6
    tv = tv - tv.mean(1, keepdims=True); tv /= np.linalg.norm(tv, axis=1, keepdims=True) + 1e-6
    best = np.empty(len(ys), np.int64); corr = np.empty(len(ys), np.float32)
    for i in range(0, len(ys), 2048):
        c = pv[i:i + 2048] @ tv.T
        best[i:i + 2048] = c.argmax(1); corr[i:i + 2048] = c.max(1)
    print("corr median %.3f, p10 %.3f" % (np.median(corr), np.percentile(corr, 10)))
    # refine at 512: search the 4x4 texels of the chosen cell plus neighbours
    tx = np.empty(len(ys), np.int32); ty = np.empty(len(ys), np.int32)
    for k in range(len(ys)):
        cy, cx = divmod(int(best[k]), S)
        y0, x0 = max(0, cy * 4 - 4), max(0, cx * 4 - 4)
        cand = Tfull[:, y0:cy * 4 + 8, x0:cx * 4 + 8, :]
        h, w = cand.shape[1:3]
        cv = cand.transpose(1, 2, 0, 3).reshape(h * w, N * 3)
        cv = cv - cv.mean(1, keepdims=True); cv /= np.linalg.norm(cv, axis=1, keepdims=True) + 1e-6
        j = int((cv @ pv[k]).argmax())
        ty[k], tx[k] = y0 + j // w, x0 + j % w
    # per pixel, per channel linear fit
    a = np.empty((len(ys), 3), np.float32); b = np.empty((len(ys), 3), np.float32)
    for c in range(3):
        x = Tfull[:, ty, tx, c]; y = P[:, ys, xs, c]          # N,K
        xm, ym = x.mean(0), y.mean(0)
        cov = ((x - xm) * (y - ym)).mean(0); var = ((x - xm) ** 2).mean(0) + 1e-3
        a[:, c] = cov / var; b[:, c] = ym - a[:, c] * xm
    # check: reconstruct every pair, report error
    err = []
    for n in range(N):
        rec = bg.copy()
        rec[ys, xs] = np.clip(a * Tfull[n, ty, tx] + b, 0, 255)
        err.append(np.abs(rec - P[n]).mean())
        if n < 6:
            Image.fromarray(np.concatenate([P[n], rec], 1).astype(np.uint8)).save(os.path.join(out, f"check{n}.png"))
    print("mean abs error %.1f (max %.1f)" % (np.mean(err), np.max(err)))
    with open(os.path.join(out, "torfmap.bin"), "wb") as o:
        o.write(b"TORF" + struct.pack("<HHI", 216, 128, len(ys)))
        for k in range(len(ys)):
            o.write(struct.pack("<HHHH3f3f", ys[k], xs[k], ty[k], tx[k], *a[k], *b[k]))
    print("wrote", os.path.join(out, "torfmap.bin"))


if __name__ == "__main__":
    main()
