"""EA BIGF/BIG4/C0FB archives (.viv/.big): list or extract.

usage: viv.py ARCHIVE                     list (size, name, first bytes)
       viv.py ARCHIVE OUTDIR [GLOB ...]   extract matching entries (RefPack-compressed entries are unpacked)
"""
import fnmatch
import os
import struct
import sys


def entries(data):
    magic = data[:4]
    if magic in (b"BIGF", b"BIG4"):
        count, = struct.unpack_from(">I", data, 8)
        p = 16
        for _ in range(count):
            off, size = struct.unpack_from(">II", data, p)
            p += 8
            end = data.index(b"\0", p)
            yield data[p:end].decode("latin-1"), off, size
            p = end + 1
    elif data[:2] == b"\xc0\xfb":
        count, = struct.unpack_from(">H", data, 4)
        p = 6
        for _ in range(count):
            off = int.from_bytes(data[p:p + 3], "big")
            size = int.from_bytes(data[p + 3:p + 6], "big")
            p += 6
            end = data.index(b"\0", p)
            yield data[p:end].decode("latin-1"), off, size
            p = end + 1
    else:
        raise SystemExit(f"unknown archive magic {magic!r}")


def refpack(src):
    """Decompress EA RefPack (10FB / 11FB / 90FB headers)."""
    flags = src[0]
    if src[1] != 0xFB:
        return None
    big = flags & 0x80
    n = 4 if big else 3
    p = 2
    if flags & 0x01:
        p += n
    size = int.from_bytes(src[p:p + n], "big")
    p += n
    out = bytearray()
    while p < len(src):
        b0 = src[p]
        if b0 < 0x80:
            b1 = src[p + 1]
            lit = b0 & 3
            out += src[p + 2:p + 2 + lit]
            p += 2 + lit
            length = ((b0 & 0x1C) >> 2) + 3
            dist = ((b0 & 0x60) << 3) + b1 + 1
        elif b0 < 0xC0:
            b1, b2 = src[p + 1], src[p + 2]
            lit = b1 >> 6
            out += src[p + 3:p + 3 + lit]
            p += 3 + lit
            length = (b0 & 0x3F) + 4
            dist = ((b1 & 0x3F) << 8) + b2 + 1
        elif b0 < 0xE0:
            b1, b2, b3 = src[p + 1], src[p + 2], src[p + 3]
            lit = b0 & 3
            out += src[p + 4:p + 4 + lit]
            p += 4 + lit
            length = ((b0 & 0x0C) << 6) + b3 + 5
            dist = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1
        elif b0 < 0xFC:
            lit = ((b0 & 0x1F) << 2) + 4
            out += src[p + 1:p + 1 + lit]
            p += 1 + lit
            continue
        else:
            lit = b0 & 3
            out += src[p + 1:p + 1 + lit]
            break
        start = len(out) - dist
        for i in range(length):
            out.append(out[start + i])
    return bytes(out[:size]) if size else bytes(out)


def unpack(blob):
    if len(blob) > 5 and blob[1] == 0xFB and blob[0] in (0x10, 0x11, 0x90, 0x91):
        try:
            return refpack(blob)
        except IndexError:
            return blob
    return blob


def main():
    data = open(sys.argv[1], "rb").read()
    if len(sys.argv) == 2:
        for name, off, size in entries(data):
            print(f"{size:>10} {name}  {data[off:off + 8].hex()}")
        return
    out, globs = sys.argv[2], sys.argv[3:] or ["*"]
    for name, off, size in entries(data):
        if not any(fnmatch.fnmatch(name.lower(), g.lower()) for g in globs):
            continue
        dest = os.path.join(out, *name.replace("\\", "/").split("/"))
        os.makedirs(os.path.dirname(dest) or ".", exist_ok=True)
        open(dest, "wb").write(unpack(data[off:off + size]))


if __name__ == "__main__":
    main()
