"""EA FSH texture banks: SHPI (NHL 2004, little-endian) and ShpF (NHL 05/06, big-endian dir).

usage: fsh.py FILE                 list entries
       fsh.py FILE OUTDIR          write every entry as PNG
As a module: entries(data) -> [(name, offset)], image(data, offset) -> PIL.Image
"""
import io
import os
import struct
import sys

from PIL import Image


def entries(data):
    if data[:4] == b"SHPI":
        n, = struct.unpack_from("<I", data, 8)
        return [(data[16 + 8 * i:20 + 8 * i].decode("latin-1"), struct.unpack_from("<I", data, 20 + 8 * i)[0]) for i in range(n)]
    if data[:4] == b"ShpF":
        n, = struct.unpack_from(">I", data, 8)
        out, p = [], 16
        for _ in range(n):
            off, _size = struct.unpack_from(">II", data, p)
            end = data.index(b"\0", p + 8)
            out.append((data[p + 8:end].decode("latin-1"), off))
            p = end + 1
        return out
    raise ValueError("not an FSH")


def _dds(fourcc, w, h, payload):
    hdr = struct.pack("<4sIIIIIII44sII4s20sI16s", b"DDS ", 124, 0x1007, h, w, 0, 0, 0, b"\0" * 44, 32, 4, fourcc, b"\0" * 20,
                      0x1000, b"\0" * 16)
    return Image.open(io.BytesIO(hdr + payload)).convert("RGBA")


def image(data, off):
    code = data[off]
    if data[:4] == b"ShpF":
        # 16-byte record header then width/height at +8/+12 (LE u32) of a second 16-byte block
        w, h = struct.unpack_from("<II", data, off + 24)
        px = off + 32
        if w == 0 or h == 0:
            w, h = struct.unpack_from("<HH", data, off + 4)
    else:
        w, h = struct.unpack_from("<HH", data, off + 4)
        px = off + 16
    if code == 0x60:
        return _dds(b"DXT1", w, h, data[px:px + w * h // 2])
    if code == 0x61:
        return _dds(b"DXT3", w, h, data[px:px + w * h])
    if code == 0x62:
        return _dds(b"DXT5", w, h, data[px:px + w * h])
    if code == 0x7D:
        return Image.frombytes("RGBA", (w, h), data[px:px + w * h * 4], "raw", "BGRA")
    raise ValueError(f"format {code:#x}")


def main():
    data = open(sys.argv[1], "rb").read()
    if data[1] == 0xFB:
        import viv
        data = viv.refpack(data)
    for name, off in entries(data):
        if len(sys.argv) == 2:
            print(name, hex(off), hex(data[off]), data[off:off + 40].hex(" "))
            continue
        try:
            img = image(data, off)
        except Exception as e:  # noqa: BLE001
            print(name, "skipped:", e)
            continue
        os.makedirs(sys.argv[2], exist_ok=True)
        img.save(os.path.join(sys.argv[2], name + ".png"))
        print(name, img.size)


if __name__ == "__main__":
    sys.path.insert(0, os.path.dirname(__file__))
    main()
