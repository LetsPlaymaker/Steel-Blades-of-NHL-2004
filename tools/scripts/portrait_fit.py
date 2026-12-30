"""Finds how NHL 06's photos (portapt.viv, 64x128) map onto NHL 2004's in-game portraits (fe\\portrait.viv,
128x128 ARGB1555): scale and offset with the best overlap of the alpha masks, over players both games have.

    python -I portrait_fit.py <portrait.viv> <portapt06.viv> [<out.png>]
"""
import struct
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, __import__("os").path.dirname(__import__("os").path.abspath(__file__)))
import fsh  # noqa: E402
import viv  # noqa: E402


def unpack(b):
    return viv.refpack(b) if b[:2] in (b"\x10\xfb", b"\x11\xfb") else b


def portrait04(data, off, size):
    f = unpack(data[off:off + size])
    px = np.array(struct.unpack_from("<16384H", f, 48), dtype=np.uint16).reshape(128, 128)
    rgb = np.stack([((px >> 10) & 31) * 255 // 31, ((px >> 5) & 31) * 255 // 31, (px & 31) * 255 // 31], -1)
    alpha = (px >> 15).astype(np.float64)
    return rgb.astype(np.uint8), alpha


def photo06(data, off, size):
    big = unpack(data[off:off + size])
    for n, o, s in viv.entries(big):
        if n.lower().endswith(".fsh"):
            f = unpack(big[o:o + s])
            (name, io), = list(fsh.entries(f))[:1]
            return fsh.image(f, io).convert("RGBA")
    return None


def main():
    d04 = open(sys.argv[1], "rb").read()
    d06 = open(sys.argv[2], "rb").read()
    p04 = {}
    for n, o, s in viv.entries(d04):
        try:
            p04[int(n.rsplit("_", 1)[1][:4])] = (o, s)
        except ValueError:
            pass
    p06 = {}
    for n, o, s in viv.entries(d06):
        if n[:4].isdigit():
            p06[int(n[:4])] = (o, s)
    common = sorted(set(p04) & set(p06))[:80]
    pairs = []
    for art in common:
        rgb, a04 = portrait04(d04, *p04[art])
        im = photo06(d06, *p06[art])
        if im is not None:
            pairs.append((art, a04, im, rgb))
    print(len(pairs), "players in both; 06 size", pairs[0][2].size)
    best = None
    for w in range(80, 161, 4):
        for h in range(120, 241, 6):
            scaled = [np.asarray(im.resize((w, h), Image.BILINEAR))[:, :, 3] / 255.0 for _, _, im, _ in pairs]
            for dx in range(-40, 41, 2):
                for dy in range(-60, 21, 2):
                    score = 0.0
                    for (_, a04, _, _), s in zip(pairs, scaled):
                        canvas = np.zeros((128, 128))
                        x0, y0 = max(0, dx), max(0, dy)
                        x1, y1 = min(128, dx + w), min(128, dy + h)
                        if x1 <= x0 or y1 <= y0:
                            continue
                        canvas[y0:y1, x0:x1] = s[y0 - dy:y1 - dy, x0 - dx:x1 - dx]
                        inter = (canvas * a04).sum()
                        union = np.maximum(canvas, a04).sum()
                        score += inter / max(union, 1)
                    score /= len(pairs)
                    if best is None or score > best[0]:
                        best = (score, w, h, dx, dy)
        print("w", w, "best so far", best, flush=True)
    print("BEST", best)
    if len(sys.argv) > 3:
        _, w, h, dx, dy = best
        sheet = Image.new("RGB", (128 * 8, 256), (90, 90, 90))
        for i, (art, a04, im, rgb) in enumerate(pairs[:8]):
            a = Image.fromarray(rgb)
            sheet.paste(a, (128 * i, 0), Image.fromarray((a04 * 255).astype(np.uint8)))
            c = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
            c.paste(im.resize((w, h), Image.BILINEAR), (dx, dy))
            sheet.paste(c, (128 * i, 128), c)
        sheet.save(sys.argv[3])


if __name__ == "__main__":
    main()
