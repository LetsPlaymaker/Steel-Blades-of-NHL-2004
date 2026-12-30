"""Prototype: jersey preview with area sampling and soft edges (compare with the launcher's point sampling).
usage: torf_smooth.py UNI_ID OUT.png   (UNI_ID e.g. 0236, taken from work/legacy jerseys.viv)"""
import os, struct, sys
import numpy as np
from PIL import Image, ImageFilter
sys.path.insert(0, os.path.dirname(__file__))
import viv, torf_map
ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
W, H = 216, 128
m = open(os.path.join(ROOT, "assets/torfmap.bin"), "rb").read()
n, = struct.unpack_from("<I", m, 8)
rec = np.frombuffer(m, dtype=np.dtype([("y","<u2"),("x","<u2"),("ty","<u2"),("tx","<u2"),("a","<f4",3),("b","<f4",3)]), count=n, offset=12)
d = open(os.path.join(ROOT, "work/legacy/game/gamedata/jerseys.viv"), "rb").read()
e = {nm.lower(): (o, s) for nm, o, s in viv.entries(d)}
tors = np.asarray(torf_map.tors(d, e, f"uni{sys.argv[1]}.viv"), dtype=np.float32)
bg = np.asarray(Image.open(os.path.join(ROOT, "work/base/fe/nhl/images2/torfs/torf0230.jpg")).convert("RGB"), dtype=np.float32)  # stand-in background

def smooth_fields(rad):
    """Masked box average of texel coords and colour fit over (2*rad+1)^2 neighbours."""
    global rec
    if rad == 0: return
    M = np.zeros((H, W)); M[rec["y"], rec["x"]] = 1
    out = rec.copy()
    fields = {"tx": rec["tx"].astype(float), "ty": rec["ty"].astype(float)}
    for c in range(3): fields[f"a{c}"] = rec["a"][:, c]; fields[f"b{c}"] = rec["b"][:, c]
    for name, vals in fields.items():
        g = np.zeros((H, W)); g[rec["y"], rec["x"]] = vals
        acc = np.zeros((H, W)); cnt = np.zeros((H, W))
        for dy in range(-rad, rad+1):
            for dx in range(-rad, rad+1):
                acc += np.roll(np.roll(g*M, dy, 0), dx, 1); cnt += np.roll(np.roll(M, dy, 0), dx, 1)
        sm = (acc / np.maximum(cnt, 1))[rec["y"], rec["x"]]
        # texel coords: keep the original where neighbours disagree a lot (UV seams)
        if name in ("tx", "ty"): sm = np.where(np.abs(sm - vals) > 6, vals, np.round(sm))
        if name == "tx": out["tx"] = sm
        elif name == "ty": out["ty"] = sm
        elif name[0] == "a": out["a"][:, int(name[1])] = sm
        else: out["b"][:, int(name[1])] = sm
    rec = out

def draw(area, soft):
    out = bg.copy(); jer = np.zeros_like(bg); mask = np.zeros((H, W), np.float32)
    tx = np.full((H, W), -1.0); ty = np.full((H, W), -1.0)
    tx[rec["y"], rec["x"]] = rec["tx"]; ty[rec["y"], rec["x"]] = rec["ty"]
    sat = np.pad(tors, ((1,0),(1,0),(0,0))).cumsum(0).cumsum(1)
    for r in rec:
        y, x = int(r["y"]), int(r["x"]); u, v = int(r["tx"]), int(r["ty"])
        k = 0
        if area:
            steps = []
            for dy, dx in ((0,1),(0,-1),(1,0),(-1,0)):
                yy, xx = y+dy, x+dx
                if 0 <= yy < H and 0 <= xx < W and tx[yy,xx] >= 0:
                    steps.append(max(abs(tx[yy,xx]-u), abs(ty[yy,xx]-v)))
            k = int(min(3, max(0, round((np.median(steps) if steps else 1) / 2))))
        y0, y1, x0, x1 = max(0,v-k), min(512,v+k+1), max(0,u-k), min(512,u+k+1)
        t = (sat[y1,x1]-sat[y0,x1]-sat[y1,x0]+sat[y0,x0]) / ((y1-y0)*(x1-x0))
        jer[y, x] = np.clip(r["a"]*t + r["b"], 0, 255); mask[y, x] = 1
    if not soft:
        out[mask > 0] = jer[mask > 0]; return out
    # spread the jersey 1 px outward, then blend with a blurred coverage
    fill = jer.copy(); cnt = mask.copy()
    acc = np.zeros_like(jer); c = np.zeros_like(mask)
    for dy in (-1,0,1):
        for dx in (-1,0,1):
            acc += np.roll(np.roll(jer*mask[...,None], dy, 0), dx, 1); c += np.roll(np.roll(mask, dy, 0), dx, 1)
    edge = (mask == 0) & (c > 0)
    fill[edge] = acc[edge] / c[edge][:, None]
    cov = np.asarray(Image.fromarray((mask*255).astype(np.uint8)).filter(ImageFilter.BoxBlur(1)), np.float32)[..., None] / 255
    cov = np.maximum(cov, mask[..., None] * 0.0)
    return cov*fill + (1-cov)*out

imgs = [draw(False, False), draw(True, True)]
smooth_fields(int(os.environ.get("RAD", "2")))
imgs.append(draw(True, True))
big = Image.new("RGB", (W*3*3, H*3))
for i, im in enumerate(imgs): big.paste(Image.fromarray(im.astype(np.uint8)).resize((W*3, H*3), Image.NEAREST), (i*W*3, 0))
big.save(sys.argv[2])
