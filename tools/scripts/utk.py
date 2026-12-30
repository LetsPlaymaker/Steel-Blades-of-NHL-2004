"""EA MicroTalk (UTK) decoder for SCHl streams, ported from vgmstream's utkdec.c (libs/utkdec.c,
ea_mt_decoder.c). Prototype for the commentary import (NHL 06 names in NHL 2004's bank).

    python -I utk.py decode <in.asf> <out.wav> [--pcm|--nopcm]   decode (default: PCM blocks for PT version >= 2)
    python -I utk.py compare <a.wav> <b.wav>                    sample differences

PCM blocks (vgmstream: version 3, or version 2 on PC): every frame starts with a marker byte (0xEE: raw PCM
samples follow the frame, overwriting part of it) and ends byte-aligned. Without them the frames run on bit by
bit inside an SCDl block.
"""
import struct
import sys
import wave

RC = [+0.000000, -0.996776, -0.990327, -0.983879, -0.977431, -0.970982, -0.964534, -0.958085,
      -0.951637, -0.930754, -0.904960, -0.879167, -0.853373, -0.827579, -0.801786, -0.775992,
      -0.750198, -0.724405, -0.698611, -0.670635, -0.619048, -0.567460, -0.515873, -0.464286,
      -0.412698, -0.361111, -0.309524, -0.257937, -0.206349, -0.154762, -0.103175, -0.051587,
      +0.000000, +0.051587, +0.103175, +0.154762, +0.206349, +0.257937, +0.309524, +0.361111,
      +0.412698, +0.464286, +0.515873, +0.567460, +0.619048, +0.670635, +0.698611, +0.724405,
      +0.750198, +0.775992, +0.801786, +0.827579, +0.853373, +0.879167, +0.904960, +0.930754,
      +0.951637, +0.958085, +0.964534, +0.970982, +0.977431, +0.983879, +0.990327, +0.996776]

# the two 256-entry codebooks, rows of 16 as in utkdec.c
CB = [
    [4, 6, 5, 9, 4, 6, 5, 13, 4, 6, 5, 10, 4, 6, 5, 17, 4, 6, 5, 9, 4, 6, 5, 14, 4, 6, 5, 10, 4, 6, 5, 21,
     4, 6, 5, 9, 4, 6, 5, 13, 4, 6, 5, 10, 4, 6, 5, 18, 4, 6, 5, 9, 4, 6, 5, 14, 4, 6, 5, 10, 4, 6, 5, 25,
     4, 6, 5, 9, 4, 6, 5, 13, 4, 6, 5, 10, 4, 6, 5, 17, 4, 6, 5, 9, 4, 6, 5, 14, 4, 6, 5, 10, 4, 6, 5, 22,
     4, 6, 5, 9, 4, 6, 5, 13, 4, 6, 5, 10, 4, 6, 5, 18, 4, 6, 5, 9, 4, 6, 5, 14, 4, 6, 5, 10, 4, 6, 5, 0,
     4, 6, 5, 9, 4, 6, 5, 13, 4, 6, 5, 10, 4, 6, 5, 17, 4, 6, 5, 9, 4, 6, 5, 14, 4, 6, 5, 10, 4, 6, 5, 21,
     4, 6, 5, 9, 4, 6, 5, 13, 4, 6, 5, 10, 4, 6, 5, 18, 4, 6, 5, 9, 4, 6, 5, 14, 4, 6, 5, 10, 4, 6, 5, 26,
     4, 6, 5, 9, 4, 6, 5, 13, 4, 6, 5, 10, 4, 6, 5, 17, 4, 6, 5, 9, 4, 6, 5, 14, 4, 6, 5, 10, 4, 6, 5, 22,
     4, 6, 5, 9, 4, 6, 5, 13, 4, 6, 5, 10, 4, 6, 5, 18, 4, 6, 5, 9, 4, 6, 5, 14, 4, 6, 5, 10, 4, 6, 5, 2],
    [4, 11, 7, 15, 4, 12, 8, 19, 4, 11, 7, 16, 4, 12, 8, 23, 4, 11, 7, 15, 4, 12, 8, 20, 4, 11, 7, 16, 4, 12, 8, 27,
     4, 11, 7, 15, 4, 12, 8, 19, 4, 11, 7, 16, 4, 12, 8, 24, 4, 11, 7, 15, 4, 12, 8, 20, 4, 11, 7, 16, 4, 12, 8, 1,
     4, 11, 7, 15, 4, 12, 8, 19, 4, 11, 7, 16, 4, 12, 8, 23, 4, 11, 7, 15, 4, 12, 8, 20, 4, 11, 7, 16, 4, 12, 8, 28,
     4, 11, 7, 15, 4, 12, 8, 19, 4, 11, 7, 16, 4, 12, 8, 24, 4, 11, 7, 15, 4, 12, 8, 20, 4, 11, 7, 16, 4, 12, 8, 3,
     4, 11, 7, 15, 4, 12, 8, 19, 4, 11, 7, 16, 4, 12, 8, 23, 4, 11, 7, 15, 4, 12, 8, 20, 4, 11, 7, 16, 4, 12, 8, 27,
     4, 11, 7, 15, 4, 12, 8, 19, 4, 11, 7, 16, 4, 12, 8, 24, 4, 11, 7, 15, 4, 12, 8, 20, 4, 11, 7, 16, 4, 12, 8, 1,
     4, 11, 7, 15, 4, 12, 8, 19, 4, 11, 7, 16, 4, 12, 8, 23, 4, 11, 7, 15, 4, 12, 8, 20, 4, 11, 7, 16, 4, 12, 8, 28,
     4, 11, 7, 15, 4, 12, 8, 19, 4, 11, 7, 16, 4, 12, 8, 24, 4, 11, 7, 15, 4, 12, 8, 20, 4, 11, 7, 16, 4, 12, 8, 3],
]
# (next model, code size, pulse value)
CMD = [(1, 8, 0.0), (1, 7, 0.0), (0, 8, 0.0), (0, 7, 0.0), (0, 2, 0.0), (0, 2, -1.0), (0, 2, 1.0), (0, 3, -1.0),
       (0, 3, 1.0), (1, 4, -2.0), (1, 4, 2.0), (1, 3, -2.0), (1, 3, 2.0), (1, 5, -3.0), (1, 5, 3.0), (1, 4, -3.0),
       (1, 4, 3.0), (1, 6, -4.0), (1, 6, 4.0), (1, 5, -4.0), (1, 5, 4.0), (1, 7, -5.0), (1, 7, 5.0), (1, 6, -5.0),
       (1, 6, 5.0), (1, 8, -6.0), (1, 8, 6.0), (1, 7, -6.0), (1, 7, 6.0)]


class Bits:
    """utkdec's LSB-first bit reader over one byte buffer (reads 0 past the end). Also records every bit read,
    so a frame can be copied into another bitstream."""

    def __init__(self, data):
        self.data, self.pos, self.value, self.count = data, 0, 0, 0
        self.log = None

    def byte(self):
        if self.pos < len(self.data):
            b = self.data[self.pos]
            self.pos += 1
            return b
        self.pos += 1
        return 0

    def init(self):
        if not self.count:
            self.value, self.count = self.byte(), 8

    def peek(self, n):
        return self.value & ((1 << n) - 1)

    def read(self, n):
        ret = self.value & ((1 << n) - 1)
        if self.log is not None:
            self.log.append((ret, n))
        self.value >>= n
        self.count -= n
        if self.count < 8:
            self.value |= self.byte() << self.count
            self.count += 8
        return ret


class Utk:
    def __init__(self, pcm_blocks):
        self.pcm = pcm_blocks
        self.parsed = False
        self.reduced = False
        self.threshold = 0
        self.gains = [0.0] * 64
        self.rc = [0.0] * 12
        self.hist = [0.0] * 12
        self.sub = [0.0] * (324 + 432)  # adapt_cb = sub[0:324], samples = sub[324:]
        self.patches = 0

    def header(self, br):
        self.reduced = br.read(1) == 1
        thre, gain, mult = br.read(4), br.read(4), br.read(6)
        self.threshold = 32 - thre
        self.gains[0] = 8.0 * (1 + gain)
        m = 1.04 + mult * 0.001
        for i in range(1, 64):
            self.gains[i] = self.gains[i - 1] * m

    def excitation(self, br, multipulse, out, start, stride):
        i = 0
        if multipulse:
            model = 0
            while i < 108:
                cmd = CB[model][br.peek(8)]
                model = CMD[cmd][0]
                br.read(CMD[cmd][1])
                if cmd > 3:
                    out[start + i] = CMD[cmd][2]
                    i += stride
                elif cmd > 1:
                    count = 7 + br.read(6)
                    if i + count * stride > 108:
                        count = (108 - i) // stride
                    while count > 0:
                        out[start + i] = 0.0
                        i += stride
                        count -= 1
                else:
                    x = 7
                    while br.read(1):
                        x += 1
                    if not br.read(1):
                        x = -x
                    out[start + i] = float(x)
                    i += stride
        else:
            while i < 108:
                code = br.peek(2)
                if code in (0, 2):
                    val, bits = 0.0, 1
                elif code == 1:
                    val, bits = -2.0, 2
                else:
                    val, bits = 2.0, 2
                br.read(bits)
                out[start + i] = val
                i += stride

    @staticmethod
    def rc_to_lpc(rc):
        tmp1, tmp2, lpc = [0.0] * 12, [0.0] * 12, [0.0] * 12
        for i in range(10, -1, -1):
            tmp2[i + 1] = rc[i]
        tmp2[0] = 1.0
        for i in range(12):
            x = -(rc[11] * tmp2[11])
            for j in range(10, -1, -1):
                x -= rc[j] * tmp2[j]
                tmp2[j + 1] = x * rc[j] + tmp2[j]
            tmp2[0] = x
            tmp1[i] = x
            for j in range(i):
                x -= tmp1[i - 1 - j] * lpc[j]
            lpc[i] = x
        return lpc

    def synth(self, offset, blocks):
        lpc = self.rc_to_lpc(self.rc)
        p = 324 + offset
        h = self.hist
        for _ in range(blocks):
            for j in range(12):
                x = self.sub[p]
                for k in range(j):
                    x += lpc[k] * h[k - j + 12]
                for k in range(j, 12):
                    x += lpc[k] * h[k - j]
                h[11 - j] = x
                self.sub[p] = x
                p += 1

    def frame_main(self, br):
        br.init()
        if not self.parsed:
            self.header(br)
            self.parsed = True
        multipulse = False
        delta = [0.0] * 12
        for i in range(12):
            if i == 0:
                idx = br.read(6)
                multipulse = idx < self.threshold
            elif i < 4:
                idx = br.read(6)
            else:
                idx = 16 + br.read(5)
            delta[i] = (RC[idx] - self.rc[i]) * 0.25
        exc = [0.0] * 118
        for i in range(4):
            lag, pv, gi = br.read(8), br.read(4), br.read(6)
            pitch_gain = pv / 15.0
            fixed = self.gains[gi]
            if not self.reduced:
                self.excitation(br, multipulse, exc, 5, 1)
            else:
                align, zero = br.read(1), br.read(1)
                self.excitation(br, multipulse, exc, 5 + align, 2)
                if zero:
                    for j in range(54):
                        exc[5 + (1 - align) + 2 * j] = 0.0
                else:
                    for j in range(5):
                        exc[j] = 0.0
                        exc[113 + j] = 0.0
                    b = 5 + (1 - align)
                    for j in range(0, 108, 2):
                        t1 = (exc[b + j - 5] + exc[b + j + 5]) * 0.01803268
                        t2 = (exc[b + j - 3] + exc[b + j + 3]) * 0.11459156
                        t3 = (exc[b + j - 1] + exc[b + j + 1]) * 0.59738597
                        exc[b + j] = t1 - t2 + t3
                    fixed *= 0.5
            for j in range(108):
                idx = max(0, 108 * i + 216 - lag + j)
                self.sub[324 + 108 * i + j] = fixed * exc[5 + j] + pitch_gain * self.sub[idx]
        for i in range(324):
            self.sub[i] = self.sub[324 + 108 + i]
        for i in range(4):
            for j in range(12):
                self.rc[j] += delta[j]
            self.synth(12 * i, 1 if i < 3 else 33)

    def frame(self, br):
        """One frame of 432 samples; returns (samples, pcm patch or None)."""
        patch = None
        if self.pcm:
            present = br.byte() == 0xEE
            self.frame_main(br)
            br.pos -= 1
            br.count = 0
            if present:
                off = struct.unpack(">h", bytes([br.byte(), br.byte()]))[0]
                cnt = struct.unpack(">h", bytes([br.byte(), br.byte()]))[0]
                vals = [struct.unpack(">h", bytes([br.byte(), br.byte()]))[0] for _ in range(cnt)]
                for k, v in enumerate(vals):
                    self.sub[324 + off + k] = float(v)
                patch = (off, vals)
                self.patches += 1
        else:
            self.frame_main(br)
        return self.sub[324:324 + 432], patch


def parse_schl(data):
    """Header tags of the PT header and the SCDl blocks: (tags, [(samples, block data)])."""
    assert data[:4] == b"SCHl"
    hsize = struct.unpack_from("<i", data, 4)[0]
    tags, p = {}, 12
    while p < hsize:
        t = data[p]
        p += 1
        if t == 0xFF:
            break
        if t in (0xFC, 0xFD, 0xFE):
            continue
        n = data[p]
        p += 1
        tags[t] = int.from_bytes(data[p:p + n], "big")
        p += n
    blocks, p = [], hsize
    while p + 8 <= len(data):
        tag = data[p:p + 4]
        size = struct.unpack_from("<i", data, p + 4)[0]
        if size < 8:
            break
        if tag == b"SCDl":
            samples = struct.unpack_from("<i", data, p + 8)[0]
            off = struct.unpack_from("<i", data, p + 12)[0]
            blocks.append((samples, data[p + 16 + off + 1:p + size]))  # one byte before the frames (0x01)
        if tag == b"SCEl":
            break
        p += size
    return tags, blocks


def round16(x):
    v = int(x + 0.5) if x >= 0 else int(x - 0.5)
    return max(-32768, min(32767, v))


def decode(data, pcm=None):
    tags, blocks = parse_schl(data)
    version = tags.get(0x80, 0)
    if pcm is None:
        pcm = version >= 2
    utk = Utk(pcm)
    total = tags.get(0x85, 0)
    out = []
    for samples, block in blocks:
        br = Bits(block)  # the bit reader starts over at every block; the decoder state does not
        done = 0
        while done < samples:
            frame, _ = utk.frame(br)
            take = min(432, samples - done)
            out.extend(round16(v) for v in frame[:take])
            done += take
    if total:
        out = out[:total]
    return tags, out, utk.patches


def set_version(header, value):
    h = bytearray(header)
    p, end = 12, struct.unpack_from("<i", h, 4)[0]
    while p < end:
        t = h[p]
        p += 1
        if t == 0xFF:
            break
        if t in (0xFC, 0xFD, 0xFE):
            continue
        n = h[p]
        p += 1
        if t == 0x80 and n == 1:
            h[p] = value
            break
        p += n
    return bytes(h)


def repack(data):
    """A stream with PCM blocks (NHL 06) as one without (NHL 2004): the frames' bits run on inside each SCDl
    block, the PCM patches are dropped (they only overwrite output samples). Returns (stream, dropped samples)."""
    hsize = struct.unpack_from("<i", data, 4)[0]
    utk = Utk(True)
    out = bytearray(set_version(data[:hsize], 1))
    dropped = 0
    p = hsize
    while p + 8 <= len(data):
        tag = data[p:p + 4]
        size = struct.unpack_from("<i", data, p + 4)[0]
        if size < 8:
            break
        if tag != b"SCDl":
            out += data[p:p + size]
            if tag == b"SCEl":
                break
            p += size
            continue
        samples = struct.unpack_from("<i", data, p + 8)[0]
        off = struct.unpack_from("<i", data, p + 12)[0]
        lead = data[p + 16 + off]
        br = Bits(data[p + 16 + off + 1:p + size])
        acc, nbits, body = 0, 0, bytearray([lead])
        done = 0
        while done < samples:
            br.log = []
            _, patch = utk.frame(br)
            if patch:
                dropped += len(patch[1])
            for value, n in br.log:
                acc |= value << nbits
                nbits += n
                while nbits >= 8:
                    body.append(acc & 0xFF)
                    acc >>= 8
                    nbits -= 8
            done += 432
        if nbits:
            body.append(acc & 0xFF)
        block = bytearray(b"SCDl") + struct.pack("<iii", 0, samples, 0) + body
        block += bytes(-len(block) % 4)
        struct.pack_into("<i", block, 4, len(block))
        out += block
        p += size
    struct.pack_into("<i", out, 4, hsize)
    return bytes(out), dropped


def write_wav(path, rate, samples):
    w = wave.open(path, "wb")
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes(struct.pack("<%dh" % len(samples), *samples))
    w.close()


def main():
    if sys.argv[1] == "decode":
        data = open(sys.argv[2], "rb").read()
        pcm = True if "--pcm" in sys.argv else False if "--nopcm" in sys.argv else None
        tags, out, patches = decode(data, pcm)
        write_wav(sys.argv[3], tags.get(0x84, 22050), out)
        print(f"version {tags.get(0x80)} rate {tags.get(0x84)} samples {len(out)} pcm patches {patches}")
    elif sys.argv[1] == "repack":
        stream, dropped = repack(open(sys.argv[2], "rb").read())
        open(sys.argv[3], "wb").write(stream)
        print(f"{len(stream)} bytes, {dropped} PCM samples dropped")
    elif sys.argv[1] == "compare":
        a, b = (wave.open(p, "rb") for p in sys.argv[2:4])
        xa = struct.unpack("<%dh" % a.getnframes(), a.readframes(a.getnframes()))
        xb = struct.unpack("<%dh" % b.getnframes(), b.readframes(b.getnframes()))
        n = min(len(xa), len(xb))
        diff = [abs(xa[i] - xb[i]) for i in range(n)]
        print(f"lengths {len(xa)} {len(xb)}, max diff {max(diff)}, samples differing {sum(1 for d in diff if d)}")


if __name__ == "__main__":
    main()
