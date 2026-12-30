"""Which NHL 07 jerseys are new designs (not in NHL 2004, not in NHL 06)? Report for the v1.1 jersey import.

usage: jersey07_new.py OUT_DIR
Needs work/base/gamedata/jerseys.viv, work/scratch/datamine/{06,07}/gamedata/jerseys.viv and the STEA tables
(db04/nhl2004PC.tdb, db06/nhl2006PC.tdb, 07/db/db.viv). Distance = mean absolute difference of the 48x48
torso thumbnails (as JerseyImport.Distance). Writes report.tsv and one sheet per team with new candidates.
"""
import io
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(__file__))
import fsh  # noqa: E402
import tdb  # noqa: E402
import viv  # noqa: E402

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
DM = os.path.join(ROOT, "work", "scratch", "datamine")
# The NHL 06 variants the import already takes (JerseyImport.Picks).
PICKS06 = {"ANA": [2], "ATL": [2], "BOS": [6], "CGY": [1, 6, 7], "CHI": [5], "CBJ": [2], "DAL": [4, 5, 6, 9, 10], "EDM": [5],
           "LA": [6, 7, 8], "MIN": [2], "MTL": [4, 5, 6], "NJ": [4, 5, 6, 7], "NYI": [5], "NYR": [5, 6], "PHI": [5],
           "PHX": [7, 8], "PIT": [6, 7], "STL": [5, 6], "TOR": [6, 7, 8]}


def entries(path):
    data = open(path, "rb").read()
    return data, {name: (off, size) for name, off, size in viv.entries(data)}


def unpack(data, off, size):
    raw = data[off:off + size]
    return viv.refpack(raw) if raw[:2] in (b"\x10\xfb", b"\x11\xfb") or raw[1:2] == b"\xfb" else raw


def tors(bank):
    e = dict(fsh.entries(bank))
    return fsh.image(bank, e["TORS"]).convert("RGB")


def thumb(img):
    return np.asarray(img.resize((48, 48), Image.BILINEAR), dtype=np.float32)


def stea(path):
    t = tdb.load(path)["STEA"][1]
    return {r["ABBR"]: r["ART_"] for r in t}


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    art04 = stea(os.path.join(DM, "db04", "nhl2004PC.tdb"))
    art06 = stea(os.path.join(DM, "db06", "nhl2006PC.tdb"))
    dbv, dbe = entries(os.path.join(DM, "07", "db", "db.viv"))
    tmp = os.path.join(out, "nhl2007PC.tdb")
    open(tmp, "wb").write(unpack(dbv, *dbe["nhl2007PC.tdb"]))
    art07 = stea(tmp)

    j04, e04 = entries(os.path.join(ROOT, "work", "base", "gamedata", "jerseys.viv"))
    j06, e06 = entries(os.path.join(DM, "06", "gamedata", "jerseys.viv"))
    j07, e07 = entries(os.path.join(DM, "07", "gamedata", "jerseys.viv"))

    def team04(art):
        res = {}
        for v in range(10):
            n = f"uni{art:03d}{v}.viv"
            if n not in e04:
                continue
            inner = unpack(j04, *e04[n])
            ie = {name: (o, s) for name, o, s in viv.entries(inner)}
            uni = next(k for k in ie if k.lower().startswith("uni"))
            res[v] = tors(unpack(inner, *ie[uni]))
        return res

    def team0x(data, ent, art):
        res = {}
        for v in range(16):
            n = f"uni{art:03d}_{v}.fsh"
            if n in ent:
                res[v] = tors(unpack(data, *ent[n]))
        return res

    rows = []
    for abbr, a04 in sorted(art04.items(), key=lambda x: x[1]):
        if abbr not in art07:
            continue
        t04 = team04(a04)
        if not t04:
            continue
        t06 = team0x(j06, e06, art06[abbr]) if abbr in art06 else {}
        t07 = team0x(j07, e07, art07[abbr])
        th04 = {v: thumb(i) for v, i in t04.items()}
        th06 = {v: thumb(i) for v, i in t06.items()}
        cands = []
        for v, img in t07.items():
            th = thumb(img)
            d04 = min(float(np.abs(th - t).mean()) for t in th04.values())
            d06 = min((float(np.abs(th - t).mean()) for t in th06.values()), default=999)
            near06 = min(th06, key=lambda k: float(np.abs(th - th06[k]).mean())) if th06 else -1
            rows.append((abbr, v, round(d04, 1), round(d06, 1), near06, near06 in PICKS06.get(abbr, [])))
            cands.append((v, img, d04, d06))
        # sheet: NHL 2004 row, NHL 06 row, NHL 07 row with distances
        cell = 128
        w = max(len(t04), len(t06), len(t07), 1) * cell
        sheet = Image.new("RGB", (w, cell * 3 + 30), (30, 30, 30))
        dr = ImageDraw.Draw(sheet)
        for r, imgs in enumerate((t04, t06)):
            for i, (v, im) in enumerate(sorted(imgs.items())):
                sheet.paste(im.resize((cell, cell)), (i * cell, r * cell))
                dr.text((i * cell + 2, r * cell + 2), f"{('04', '06')[r]}:{v}", fill=(255, 255, 0))
        for i, (v, im, d04, d06) in enumerate(sorted(cands, key=lambda c: c[0])):
            sheet.paste(im.resize((cell, cell)), (i * cell, 2 * cell))
            dr.text((i * cell + 2, 2 * cell + 2), f"07:{v}", fill=(255, 255, 0))
            dr.text((i * cell + 2, 3 * cell + 4), f"{d04:.0f}/{d06:.0f}", fill=(255, 255, 255))
        sheet.save(os.path.join(out, f"{abbr}.png"))
    with open(os.path.join(out, "report.tsv"), "w", encoding="utf-8") as f:
        f.write("team\tvar07\td04\td06\tnearest06\tnearest_is_pick06\n")
        for r in rows:
            f.write("\t".join(map(str, r)) + "\n")
    print(len(rows), "NHL 07 jerseys compared")


if __name__ == "__main__":
    main()
