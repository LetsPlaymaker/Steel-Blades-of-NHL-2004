"""MicroTalk (UTK) encoder: a mono WAV as an NHL 2004 play-by-play name stream (SCHl, codec 0x04, version 1).

    python -I mt_encode.py <in.wav> <out.asf> [<decoded.wav>]

Ported from utkencode.c by Andrew D'Addesio ("Fatbag", public domain / UNLICENSE,
https://github.com/daddesio/utkencode): halved innovation, Huffman threshold 24, innovation gain 64 * 1.068^n,
the parameters NHL 2004's own names use. The game's commentary player decodes every name as MicroTalk,
whatever the codec tag says (an EA-XA stream played as noise).

Stream layout as in NHL 2004's bank: the first SCDl block holds 4 frames (432 samples each), every further one
3; a block's data starts with one byte (0x01 in the first block, 0x00 after), then the frames' bits, LSB first,
running on from frame to frame and padded to a byte at the block's end. The 15 header bits come once, at the
start of the first block. The decoder state runs on across blocks.
"""
import math
import struct
import sys
import os
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import utk  # noqa: E402

RC = utk.RC
FRAME, SUB = 432, 108
HUFF_THRESHOLD, INNGAIN_SIG, INNGAIN_BASE = 24, 64, 1.068
BITRATE = 37000  # what NHL 2004's names use (about 300 bytes per 1296 samples at 20 kHz)

# (bits value, bit count) for -13..+13, two models (utkencode.c)
HUFF = [
    [(16255, 16), (8063, 15), (3967, 14), (1919, 13), (895, 12), (383, 11), (127, 10), (63, 8), (31, 7), (15, 6),
     (7, 5), (3, 4), (2, 2), (0, 2), (1, 2), (11, 4), (23, 5), (47, 6), (95, 7), (191, 8), (639, 10), (1407, 11),
     (2943, 12), (6015, 13), (12159, 14), (24447, 15), (49023, 16)],
    [(8127, 15), (4031, 14), (1983, 13), (959, 12), (447, 11), (191, 10), (63, 9), (31, 7), (15, 6), (7, 5), (3, 4),
     (1, 3), (2, 3), (0, 2), (6, 3), (5, 3), (11, 4), (23, 5), (47, 6), (95, 7), (319, 9), (703, 10), (1471, 11),
     (3007, 12), (6079, 13), (12223, 14), (24511, 15)],
]

GAINS = [float(INNGAIN_SIG)]
for _ in range(63):
    GAINS.append(GAINS[-1] * INNGAIN_BASE)


def rnd(x):
    return int(x + 0.5) if x >= 0 else int(x - 0.5)


class Bits:
    """LSB-first bit writer (utkencode's bit_writer_context) as a list of (value, count)."""

    def __init__(self):
        self.parts, self.count = [], 0

    def write(self, value, n):
        self.parts.append((value & ((1 << n) - 1), n))
        self.count += n

    def extend(self, other):
        self.parts += other.parts
        self.count += other.count

    def to_bytes(self):
        acc, nbits, out = 0, 0, bytearray()
        for v, n in self.parts:
            acc |= v << nbits
            nbits += n
            while nbits >= 8:
                out.append(acc & 0xFF)
                acc >>= 8
                nbits -= 8
        if nbits:
            out.append(acc & 0xFF)
        return bytes(out)


def find_rc(x):
    r = [sum(x[j] * x[j + i] for j in range(FRAME - i)) for i in range(13)]
    k, a, xv = [0.0] * 12, [0.0] * 12, [0.0] * 12
    y = r[1:]
    if abs(r[0]) <= 1 / 32768:
        return [0.0] * 12
    a[0], e = 1.0, r[0]
    xv[0] = y[0] / r[0]
    for i in range(1, 12):
        u = sum(a[j] * r[i - j] for j in range(i))
        k[i - 1] = -u / e
        e += u * k[i - 1]
        if abs(e) <= 1 / 32768:
            return [0.0] * 12
        tmp = a[:i]
        a[i] = 0.0
        for j in range(1, i + 1):
            a[j] += k[i - 1] * tmp[i - j]
        m = y[i] - sum(xv[j] * r[i - j] for j in range(i))
        m /= e
        xv[i] = 0.0
        for j in range(i + 1):
            xv[j] += m * a[i - j]
    k[11] = -xv[11]
    return k


def rc_to_lpc(k):
    a = [1.0] + [0.0] * 12
    for i in range(1, 13):
        tmp = a[:i]
        a[i] = 0.0
        for j in range(1, i + 1):
            a[j] += k[i - 1] * tmp[i - j]
    return [-a[i] for i in range(1, 13)]


def quantize(v, table):
    return min(range(len(table)), key=lambda i: abs(v - table[i]))


def interp_error(a, z, x, o):
    err = 0.0
    for i in range(1 - a, SUB, 2):
        if z:
            err += x[o + i] ** 2
        else:
            p = ((x[o + i - 1] + x[o + i + 1]) * .5973859429 - (x[o + i - 3] + x[o + i + 3]) * .1145915613
                 + (x[o + i - 5] + x[o + i + 5]) * .0180326793)
            err += (p - x[o + i]) ** 2
    return err


def encode_huffman(inn, o, pow_, a, z):
    gain = GAINS[pow_] * (1.0 if z else 0.5)
    bw = Bits()
    bw.write(pow_ | a << 6 | z << 7, 8)
    values, out, err = [0] * SUB, [0.0] * SUB, 0.0
    for i in range(a, SUB, 2):
        values[i] = rnd(max(-13.0, min(13.0, inn[o + i] / gain)))
        out[i] = gain * values[i]
        err += (out[i] - inn[o + i]) ** 2
    zeros, counter = [0] * SUB, 0
    for i in range(SUB - 2 - a, -1, -2):  # the decoder's off-by-one for a=1 (utkencode.c)
        counter = counter + 1 if values[i] == 0 else 0
        zeros[i] = counter
    i, model = a, 0
    while i < SUB:
        if zeros[i] >= 7:
            n = min(zeros[i], 70)
            if model == 0:
                bw.write(255 | (n - 7) << 8, 14)
            else:
                bw.write(127 | (n - 7) << 7, 13)
            model = 0
            i += n * 2
        else:
            v = values[i]
            bw.write(*HUFF[model][13 + v])
            model = 1 if (v < -1 or v > 1) else 0
            i += 2
    return bw, out, err


def encode_triangular(inn, o, pow_, a, z):
    gain = 2.0 * GAINS[pow_] * (1.0 if z else 0.5)
    bw = Bits()
    bw.write(pow_ | a << 6 | z << 7, 8)
    out, err = [0.0] * SUB, 0.0
    for i in range(a, SUB, 2):
        v = rnd(max(-1.0, min(1.0, inn[o + i] / gain)))
        if v > 0:
            bw.write(3, 2)
        elif v < 0:
            bw.write(1, 2)
        else:
            bw.write(0, 1)
        out[i] = gain * v
        err += (out[i] - inn[o + i]) ** 2
    return bw, out, err


def encode_innovation(bw, inn, o, huffman, target):
    """inn[o-5 .. o+113): the innovation with 5 zeros each side; replaced by its quantised version."""
    best = (math.inf, 0, 1)
    for a, z in ((0, 1), (1, 1), (0, 0), (1, 0)):
        e = interp_error(a, z, inn, o)
        if e < best[0]:
            best = (e, a, z)
    _, a, z = best
    for i in range(a, SUB, 2):  # low pass for the downsampling
        inn[o + i] = (1.0 if z else 0.5) * (inn[o + i] + (inn[o + i - 1] + inn[o + i + 1]) * 0.6189590521549956
                                             + (inn[o + i - 3] + inn[o + i + 3]) * -0.1633990749076792
                                             + (inn[o + i - 5] + inn[o + i + 5]) * 0.05858453198856907)
    chosen = None
    if huffman:
        peak = max(abs(inn[o + i]) for i in range(a, SUB, 2))
        i = 62
        while i >= 0 and not (GAINS[i] * (1.0 if z else 0.5) * 13.5 < peak):
            i -= 1
        min_pow, best_d = min(i + 1, 63), None  # louder than the largest gain: clipped rather than nothing
        for p in range(min_pow, 64):
            enc = encode_huffman(inn, o, p, a, z)
            d = abs(enc[0].count - target)
            if best_d is None or d < best_d:
                best_d, chosen = d, enc
    else:
        best_e = None
        for p in range(64):
            enc = encode_triangular(inn, o, p, a, z)
            if best_e is None or enc[2] < best_e:
                best_e, chosen = enc[2], enc
    bits, out, _ = chosen
    bw.extend(bits)
    for i in range(SUB):
        inn[o + i] = out[i]
    for i in range(1 - a, SUB, 2):  # as the decoder rebuilds the other half
        if z:
            inn[o + i] = 0.0
        else:
            inn[o + i] = ((inn[o + i - 1] + inn[o + i + 1]) * .5973859429 - (inn[o + i - 3] + inn[o + i + 3]) * .1145915613
                          + (inn[o + i - 5] + inn[o + i + 5]) * .0180326793)


def encode(samples, rate):
    """Frames as bit lists (the first one starts with the 15 header bits)."""
    inp = [0.0] * (12 + FRAME)
    acb = [0.0] * (324 + FRAME)
    prev_rc = [0.0] * 12
    target = rnd(BITRATE * FRAME / rate / 4) - 18
    frames = []
    for f in range(0, len(samples), FRAME):
        bw = Bits()
        if f == 0:
            bw.write(1, 1)
            bw.write(32 - HUFF_THRESHOLD, 4)
            bw.write(INNGAIN_SIG // 8 - 1, 4)
            bw.write(rnd((INNGAIN_BASE - 1.04) * 1000), 6)
        chunk = list(samples[f:f + FRAME])
        inp[12:] = [float(v) for v in chunk] + [0.0] * (FRAME - len(chunk))
        rc = find_rc(inp[12:])
        huffman = False
        for i in range(4):
            idx = 1 + quantize(rc[i], RC[1:])
            bw.write(idx, 6)
            rc[i] = RC[idx]
            if i == 0 and idx < HUFF_THRESHOLD:
                huffman = True
        for i in range(4, 12):
            idx = quantize(rc[i], RC[16:48])
            bw.write(idx, 5)
            rc[i] = RC[16 + idx]
        delta = [(rc[i] - prev_rc[i]) / 4 for i in range(12)]
        cur = prev_rc[:]
        for i in range(4):
            for j in range(12):
                cur[j] += delta[j]
            lpc = rc_to_lpc(cur)
            n = 12 if i < 3 else 396
            for k in range(n):
                s = 12 + 12 * i + k
                acb[324 + 12 * i + k] = inp[s] - sum(lpc[j] * inp[s - 1 - j] for j in range(12))
        inp[:12] = inp[FRAME:FRAME + 12]
        prev_rc = cur
        for i in range(4):
            e0 = 324 + SUB * i
            best_lag, best_corr = 108, 0.0
            for lag in range(108, 324):
                c = sum(acb[e0 + j] * acb[e0 + j - lag] for j in range(SUB))
                if c > best_corr:
                    best_lag, best_corr = lag, c
            energy = sum(acb[e0 + j - best_lag] ** 2 for j in range(SUB))
            if energy >= 1 / 32768:
                gain = max(0.0, min(1.0, best_corr / energy))
            else:
                best_lag, gain = 108, 0.0
            bw.write(best_lag - 108, 8)
            gi = rnd(gain * 15)
            bw.write(gi, 4)
            gain = gi / 15
            inn = [0.0] * 5 + [acb[e0 + j] - gain * acb[e0 + j - best_lag] for j in range(SUB)] + [0.0] * 5
            encode_innovation(bw, inn, 5, huffman, target)
            for j in range(SUB):
                acb[e0 + j] = inn[5 + j] + gain * acb[e0 + j - best_lag]
        acb[:324] = acb[FRAME:FRAME + 324]
        frames.append(bw)
    return frames


def tag(t, value):
    raw = value.to_bytes(max(1, (value.bit_length() + 7) // 8), "big")
    return bytes([t, len(raw)]) + raw


def stream(samples, rate):
    frames = encode(samples, rate)
    head = b"PT\0\0" + bytes([0x06, 0x01, 0x65, 0xFD]) + tag(0x80, 1) + tag(0x85, len(samples)) + tag(0x84, rate) \
        + tag(0xA0, 0x04) + b"\xFF"
    head += bytes(-(8 + len(head)) % 4)
    out = bytearray(b"SCHl" + struct.pack("<i", 8 + len(head)) + head)
    groups, i = [], 0
    while i < len(frames):
        n = 4 if i == 0 else 3
        groups.append(frames[i:i + n])
        i += n
    out += b"SCCl" + struct.pack("<ii", 12, len(groups))
    left = len(samples)
    for gi, g in enumerate(groups):
        n = min(left, len(g) * FRAME)
        left -= n
        bw = Bits()
        for fr in g:
            bw.extend(fr)
        block = bytearray(b"SCDl" + struct.pack("<iii", 0, n, 0) + bytes([1 if gi == 0 else 0]) + bw.to_bytes())
        block += bytes(-len(block) % 4)
        struct.pack_into("<i", block, 4, len(block))
        out += block
    out += b"SCEl" + struct.pack("<i", 8)
    out += bytes(-len(out) % 256)  # the bank stores 256-byte blocks
    return bytes(out)


def main():
    w = wave.open(sys.argv[1], "rb")
    assert w.getnchannels() == 1 and w.getsampwidth() == 2
    rate = w.getframerate()
    raw = w.readframes(w.getnframes())
    w.close()
    samples = struct.unpack("<%dh" % (len(raw) // 2), raw)
    data = stream(samples, rate)
    open(sys.argv[2], "wb").write(data)
    _, back, _ = utk.decode(data, pcm=False)
    sig = sum(v * v for v in samples)
    err = sum((a - b) ** 2 for a, b in zip(samples, back))
    print(f"{sys.argv[2]}: {len(samples)} samples at {rate} Hz, {len(data)} bytes, "
          f"{len(data) * 8 * rate / len(samples) / 1000:.0f} kbit/s, SNR {10 * math.log10(sig / max(err, 1)):.1f} dB")
    if len(sys.argv) > 3:
        utk.write_wav(sys.argv[3], rate, back)


if __name__ == "__main__":
    main()
