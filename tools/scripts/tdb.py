"""EA TDB database (NHL 2004-2006 PC, little-endian "DB\\0\\x08").

usage: tdb.py FILE                 list tables and fields
       tdb.py FILE TABLE [N]       dump the first N records of a table (default 20)
As a module: load(path) -> {table: (fields, records)}, records are dicts.
"""
import struct
import sys


def _bits(rec, off, length):
    # PC files: the record is one little-endian integer, bit offsets count from its LSB.
    return (int.from_bytes(rec, "little") >> off) & ((1 << length) - 1)


def load(path, only=None):
    d = open(path, "rb").read()
    assert d[:2] == b"DB", path
    n, = struct.unpack_from("<I", d, 0x10)
    base = 0x18 + 8 * n
    tables = {}
    for i in range(n):
        name = d[0x18 + 8 * i:0x1C + 8 * i].decode("latin-1")
        if only and name not in only:
            continue
        o = base + struct.unpack_from("<I", d, 0x1C + 8 * i)[0]
        reclen, = struct.unpack_from("<I", d, o + 8)
        maxrec, currec = struct.unpack_from("<HH", d, o + 20)
        nfields = d[o + 28]
        fields = []
        p = o + 40
        for _ in range(nfields):
            ftype, bitoff, fname, bitlen = struct.unpack_from("<I I 4s I", d, p)
            fields.append((fname.decode("latin-1"), ftype, bitoff, bitlen))
            p += 16
        records = []
        for r in range(currec):
            rec = d[p + r * reclen:p + (r + 1) * reclen]
            row = {}
            for fname, ftype, bitoff, bitlen in fields:
                if ftype == 0:  # string
                    s = rec[bitoff // 8:(bitoff + bitlen) // 8]
                    row[fname] = s.split(b"\0")[0].decode("latin-1")
                else:
                    v = _bits(rec, bitoff, bitlen)
                    if ftype == 2 and v >> (bitlen - 1):
                        v -= 1 << bitlen
                    row[fname] = v
            records.append(row)
        tables[name] = (fields, records)
    return tables


def main():
    if len(sys.argv) == 2:
        for name, (fields, recs) in load(sys.argv[1]).items():
            print(f"{name} ({len(recs)} records): " + " ".join(f"{f[0]}:{f[1]}/{f[3]}" for f in fields))
        return
    t = sys.argv[2]
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 20
    fields, recs = load(sys.argv[1], {t})[t]
    for r in recs[:count]:
        print(r)


if __name__ == "__main__":
    main()
