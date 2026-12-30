"""Builds a spoken name from pieces of other name recordings (prototype for missing commentary names).

    python -I splice.py analyze <wav> [...]
        per 10 ms frame: energy (dB), zero crossings, and the dips between syllables
    python -I splice.py build <out.wav> <piece> [<piece> ...] [--gap ms] [--fade ms]
        piece = file.wav@start-end (ms; empty start/end = from the start / to the end),
        optional :gain (dB) and :pitch (semitones, by resampling, changes the length too)

Pieces are level-matched to the first piece (RMS of their voiced part), joined with a short crossfade and the
result is trimmed. Decoded takes come from pbp_extract.py + vgmstream-cli.
"""
import math
import struct
import sys
import wave

FRAME_MS = 10


def load(path):
    w = wave.open(path, "rb")
    rate, n = w.getframerate(), w.getnframes()
    raw = w.readframes(n)
    w.close()
    return rate, list(struct.unpack("<%dh" % (len(raw) // 2), raw))


def save(path, rate, x):
    w = wave.open(path, "wb")
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes(struct.pack("<%dh" % len(x), *[max(-32768, min(32767, int(round(v)))) for v in x]))
    w.close()


def frames(rate, x):
    step = rate * FRAME_MS // 1000
    out = []
    for i in range(0, len(x) - step + 1, step):
        f = x[i:i + step]
        e = sum(v * v for v in f) / step
        zc = sum(1 for a, b in zip(f, f[1:]) if (a < 0) != (b < 0))
        out.append((10 * math.log10(e + 1), zc))
    return out


def analyze(path):
    rate, x = load(path)
    fr = frames(rate, x)
    peak = max(e for e, _ in fr)
    active = [i for i, (e, _) in enumerate(fr) if e > peak - 35]
    a, b = (active[0], active[-1]) if active else (0, len(fr) - 1)
    print(f"{path.split(chr(92))[-1]}: {len(x) * 1000 // rate} ms, speech {a * FRAME_MS}-{(b + 1) * FRAME_MS} ms")
    line = []
    for i in range(a, b + 1):
        e, zc = fr[i]
        level = max(0, int((e - (peak - 40)) / 4))
        kind = "s" if zc > 12 else "v" if e > peak - 25 else "."
        line.append(f"{i * FRAME_MS:5d} {kind} {'#' * level}")
    # dips: local minima of the smoothed energy inside the speech, at least 6 dB under both neighbours' maxima
    sm = [sum(fr[j][0] for j in range(max(0, i - 1), min(len(fr), i + 2))) / (min(len(fr), i + 2) - max(0, i - 1))
          for i in range(len(fr))]
    dips = []
    for i in range(a + 3, b - 2):
        if sm[i] == min(sm[i - 2:i + 3]):
            left, right = max(sm[a:i]), max(sm[i + 1:b + 1])
            if min(left, right) - sm[i] >= 6:
                dips.append(i * FRAME_MS)
    print("  dips at", dips)
    print("\n".join(line))


def resample(x, factor):
    """factor > 1 = higher pitch and shorter (linear interpolation)."""
    n = int(len(x) / factor)
    out = []
    for i in range(n):
        p = i * factor
        j = int(p)
        f = p - j
        out.append(x[j] * (1 - f) + (x[j + 1] if j + 1 < len(x) else 0) * f)
    return out


def voiced_rms(rate, x):
    fr = frames(rate, x)
    if not fr:
        return 1.0
    peak = max(e for e, _ in fr)
    step = rate * FRAME_MS // 1000
    sel = [x[i * step:(i + 1) * step] for i, (e, _) in enumerate(fr) if e > peak - 15]
    flat = [v for f in sel for v in f]
    return math.sqrt(sum(v * v for v in flat) / max(1, len(flat))) or 1.0


def piece(spec):
    gain, pitch = 0.0, 0.0
    parts = spec.split(":")
    for extra in parts[1:]:
        if extra.startswith("p"):
            pitch = float(extra[1:])
        else:
            gain = float(extra)
    path, _, rng = parts[0].partition("@")
    rate, x = load(path)
    s, _, e = rng.partition("-")
    start = int(s) * rate // 1000 if s else 0
    end = int(e) * rate // 1000 if e else len(x)
    seg = x[start:end]
    if pitch:
        seg = resample(seg, 2 ** (pitch / 12))
    return rate, [v * 10 ** (gain / 20) for v in seg]


def build(out, specs, gap_ms, fade_ms):
    pieces = [piece(s) for s in specs]
    rate = pieces[0][0]
    ref = voiced_rms(rate, pieces[0][1])
    fade = rate * fade_ms // 1000
    result = []
    for i, (r, seg) in enumerate(pieces):
        if r != rate:
            seg = resample(seg, r / rate)
        if i:
            k = ref / voiced_rms(rate, seg)
            seg = [v * k for v in seg]
        seg = list(seg)
        if not result:
            result = seg
            continue
        if gap_ms:
            result += [0.0] * (rate * gap_ms // 1000)
            result += seg
            continue
        n = min(fade, len(result), len(seg))
        for j in range(n):
            t = (j + 0.5) / n
            a = math.cos(t * math.pi / 2)
            b = math.sin(t * math.pi / 2)
            result[len(result) - n + j] = result[len(result) - n + j] * a + seg[j] * b
        result += seg[n:]
    # short fades at both ends against clicks
    edge = rate * 5 // 1000
    for j in range(min(edge, len(result))):
        result[j] *= j / edge
        result[-1 - j] *= j / edge
    save(out, rate, result)
    print(f"{out}: {len(result) * 1000 // rate} ms")


def main():
    if sys.argv[1] == "analyze":
        for p in sys.argv[2:]:
            analyze(p)
    elif sys.argv[1] == "build":
        args = sys.argv[3:]
        gap = int(args[args.index("--gap") + 1]) if "--gap" in args else 0
        fade = int(args[args.index("--fade") + 1]) if "--fade" in args else 12
        specs = [a for i, a in enumerate(args) if not a.startswith("--") and (i == 0 or args[i - 1] not in ("--gap", "--fade"))]
        build(sys.argv[2], specs, gap, fade)


if __name__ == "__main__":
    main()
