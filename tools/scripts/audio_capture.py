"""Reads a STEELBLADES_CAPTURE_AUDIO file (soundlog.cpp) and finds clips in what the game played.

    python -I audio_capture.py <capture.bin> [<clip.wav> ...] [--wav <dir>]

Per sound buffer: its writes joined in order (the game's mix), as a mono 16 kHz signal. Each clip is searched by
normalised cross-correlation on the signal envelope-free waveform; the best places are printed with their score
(a clip that was played scores far above the background, typically > 0.5).
"""
import os
import struct
import sys
import wave

import numpy as np

RATE = 16000


def read_capture(path):
    data = open(path, "rb").read()
    p, streams = 0, {}
    while p + 20 <= len(data):
        num, rate, ch, bits, n, tick = struct.unpack_from("<IIHHII", data, p)
        p += 20
        chunk = data[p:p + n]
        p += n
        s = streams.setdefault(num, {"rate": rate, "ch": ch, "bits": bits, "parts": [], "tick": tick})
        s["parts"].append(chunk)
    out = {}
    for num, s in streams.items():
        if s["bits"] != 16:
            continue
        raw = b"".join(s["parts"])
        x = np.frombuffer(raw[:len(raw) // (2 * s["ch"]) * 2 * s["ch"]], dtype="<i2").astype(np.float64)
        x = x.reshape(-1, s["ch"]).mean(axis=1)
        out[num] = (s["rate"], s["ch"], resample(x, s["rate"], RATE))
    return out


def resample(x, src, dst):
    if src == dst or len(x) == 0:
        return x
    n = int(len(x) * dst / src)
    return np.interp(np.arange(n) * src / dst, np.arange(len(x)), x)


def load_wav(path):
    w = wave.open(path, "rb")
    rate, n = w.getframerate(), w.getnframes()
    x = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float64)
    w.close()
    return resample(x, rate, RATE)


def ncc(signal, clip):
    """Normalised cross-correlation of clip against every position of signal (FFT)."""
    m = len(clip)
    clip = clip - clip.mean()
    clip /= np.linalg.norm(clip) or 1
    size = 1 << int(np.ceil(np.log2(len(signal) + m)))
    corr = np.fft.irfft(np.fft.rfft(signal, size) * np.conj(np.fft.rfft(clip, size)), size)[:len(signal) - m + 1]
    c = np.concatenate([[0], np.cumsum(signal)])
    c2 = np.concatenate([[0], np.cumsum(signal * signal)])
    s1 = c[m:] - c[:-m]
    s2 = c2[m:] - c2[:-m]
    var = np.maximum(s2 - s1 * s1 / m, 1e-9)
    return corr / np.sqrt(var)


def main():
    args = sys.argv[2:]
    wav_dir = args[args.index("--wav") + 1] if "--wav" in args else None
    clips = [a for i, a in enumerate(args) if a.endswith(".wav") and (i == 0 or args[i - 1] != "--wav")]
    streams = read_capture(sys.argv[1])
    for num, (rate, ch, x) in sorted(streams.items()):
        print(f"buffer {num}: {rate} Hz, {ch} ch, {len(x) / RATE:.1f} s")
        if wav_dir:
            os.makedirs(wav_dir, exist_ok=True)
            w = wave.open(os.path.join(wav_dir, f"buffer{num}.wav"), "wb")
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(np.clip(x, -32768, 32767).astype("<i2").tobytes())
            w.close()
        for clip in clips:
            c = load_wav(clip)
            if len(c) >= len(x):
                continue
            r = np.abs(ncc(x, c))
            best = []
            for _ in range(3):
                i = int(np.argmax(r))
                best.append((r[i], i / RATE))
                r[max(0, i - RATE):i + RATE] = 0
            print(f"  {os.path.basename(clip)}: " + ", ".join(f"{s:.2f} at {t:.1f} s" for s, t in best))


if __name__ == "__main__":
    main()
