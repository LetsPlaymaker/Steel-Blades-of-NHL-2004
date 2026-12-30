using System.Buffers.Binary;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// Decoding and encoding of NHL 2004's MicroTalk streams (version 1: no PCM blocks), for the commentary names
/// built from pieces of other names (<see cref="SplicedNames"/>).
///
/// The commentary player decodes every name as MicroTalk, whatever the stream's codec tag says: an EA-XA stream
/// (codec 0x0A, which the game decodes elsewhere) came out as full-scale noise in the game's mix.
///
/// <see cref="Decode"/> follows vgmstream's utkdec.c (ISC licence), as tools\scripts\utk.py (checked against
/// vgmstream: differences of 1). <see cref="Encode"/> is a port of utkencode.c by Andrew D'Addesio (public
/// domain, https://github.com/daddesio/utkencode) with the parameters NHL 2004's own names have (halved
/// innovation, Huffman threshold 24, innovation gain 64 · 1.068ⁿ), as tools\scripts\mt_encode.py. The stream is
/// laid out like NHL 2004's: 4 frames in the first SCDl block, 3 in each further one, every block starting with
/// one byte (0x01 in the first, 0x00 after) and its frames' bits padded to a byte at its end.
/// </summary>
public static partial class MicroTalk
{
    private const int Sub = 108;

    // utkdec.c utk_rc_table
    private static readonly float[] RcTable =
    [
        +0.000000f, -0.996776f, -0.990327f, -0.983879f, -0.977431f, -0.970982f, -0.964534f, -0.958085f,
        -0.951637f, -0.930754f, -0.904960f, -0.879167f, -0.853373f, -0.827579f, -0.801786f, -0.775992f,
        -0.750198f, -0.724405f, -0.698611f, -0.670635f, -0.619048f, -0.567460f, -0.515873f, -0.464286f,
        -0.412698f, -0.361111f, -0.309524f, -0.257937f, -0.206349f, -0.154762f, -0.103175f, -0.051587f,
        +0.000000f, +0.051587f, +0.103175f, +0.154762f, +0.206349f, +0.257937f, +0.309524f, +0.361111f,
        +0.412698f, +0.464286f, +0.515873f, +0.567460f, +0.619048f, +0.670635f, +0.698611f, +0.724405f,
        +0.750198f, +0.775992f, +0.801786f, +0.827579f, +0.853373f, +0.879167f, +0.904960f, +0.930754f,
        +0.951637f, +0.958085f, +0.964534f, +0.970982f, +0.977431f, +0.983879f, +0.990327f, +0.996776f,
    ];

    // utkdec.c utk_commands: the pulse of commands 4..28
    private static readonly double[] Pulses =
    [
        0, 0, 0, 0, 0, -1, 1, -1, 1, -2, 2, -2, 2, -3, 3, -3, 3, -4, 4, -4, 4, -5, 5, -5, 5, -6, 6, -6, 6,
    ];

    // ------------------------------------------------------------------ decoding

    private sealed class Decoder
    {
        private bool _parsed, _reduced;
        private int _threshold;
        private readonly double[] _gains = new double[64];
        private readonly double[] _rc = new double[12];
        private readonly double[] _hist = new double[12];
        public readonly double[] Sub = new double[324 + FrameSamples];  // adaptive codebook, then the frame

        private void Excitation(BitReader br, bool multipulse, double[] o, int start, int stride)
        {
            int i = 0;
            if (multipulse)
            {
                int model = 0;
                while (i < MicroTalk.Sub)
                {
                    int cmd = Codebooks[model][br.Peek(8)];
                    model = Commands[cmd].Next;
                    br.Read(Commands[cmd].Size);
                    if (cmd > 3)
                    {
                        o[start + i] = Pulses[cmd];
                        i += stride;
                    }
                    else if (cmd > 1)
                    {
                        int count = 7 + br.Read(6);
                        if (i + count * stride > MicroTalk.Sub) count = (MicroTalk.Sub - i) / stride;
                        for (; count > 0; count--, i += stride) o[start + i] = 0;
                    }
                    else
                    {
                        int x = 7;
                        while (br.Read(1) != 0) x++;
                        if (br.Read(1) == 0) x = -x;
                        o[start + i] = x;
                        i += stride;
                    }
                }
            }
            else
                while (i < MicroTalk.Sub)
                {
                    int code = br.Peek(2);
                    (double v, int bits) = code switch { 1 => (-2.0, 2), 3 => (2.0, 2), _ => (0.0, 1) };
                    br.Read(bits);
                    o[start + i] = v;
                    i += stride;
                }
        }

        private static double[] RcToLpc(double[] rc)
        {
            double[] tmp1 = new double[12], tmp2 = new double[12], lpc = new double[12];
            for (int i = 10; i >= 0; i--) tmp2[i + 1] = rc[i];
            tmp2[0] = 1;
            for (int i = 0; i < 12; i++)
            {
                double x = -(rc[11] * tmp2[11]);
                for (int j = 10; j >= 0; j--)
                {
                    x -= rc[j] * tmp2[j];
                    tmp2[j + 1] = x * rc[j] + tmp2[j];
                }
                tmp2[0] = x;
                tmp1[i] = x;
                for (int j = 0; j < i; j++) x -= tmp1[i - 1 - j] * lpc[j];
                lpc[i] = x;
            }
            return lpc;
        }

        private void Synth(int offset, int blocks)
        {
            var lpc = RcToLpc(_rc);
            int p = 324 + offset;
            for (int b = 0; b < blocks; b++)
                for (int j = 0; j < 12; j++)
                {
                    double x = Sub[p];
                    for (int k = 0; k < j; k++) x += lpc[k] * _hist[k - j + 12];
                    for (int k = j; k < 12; k++) x += lpc[k] * _hist[k - j];
                    _hist[11 - j] = x;
                    Sub[p++] = x;
                }
        }

        public void Frame(BitReader br)
        {
            br.Init();
            if (!_parsed)
            {
                _reduced = br.Read(1) == 1;
                _threshold = 32 - br.Read(4);
                _gains[0] = 8.0 * (1 + br.Read(4));
                double m = 1.04 + br.Read(6) * 0.001;
                for (int i = 1; i < 64; i++) _gains[i] = _gains[i - 1] * m;
                _parsed = true;
            }
            bool multipulse = false;
            var delta = new double[12];
            for (int i = 0; i < 12; i++)
            {
                int idx = i < 4 ? br.Read(6) : 16 + br.Read(5);
                if (i == 0) multipulse = idx < _threshold;
                delta[i] = (RcTable[idx] - _rc[i]) * 0.25;
            }
            var exc = new double[118];
            for (int s = 0; s < 4; s++)
            {
                int lag = br.Read(8);
                double pitchGain = br.Read(4) / 15.0;
                double fixedGain = _gains[br.Read(6)];
                if (!_reduced)
                    Excitation(br, multipulse, exc, 5, 1);
                else
                {
                    int align = br.Read(1), zero = br.Read(1);
                    Excitation(br, multipulse, exc, 5 + align, 2);
                    if (zero != 0)
                        for (int j = 0; j < 54; j++) exc[5 + (1 - align) + 2 * j] = 0;
                    else
                    {
                        for (int j = 0; j < 5; j++) exc[j] = exc[113 + j] = 0;
                        int b = 5 + (1 - align);
                        for (int j = 0; j < 108; j += 2)
                            exc[b + j] = (exc[b + j - 5] + exc[b + j + 5]) * 0.01803268
                                         - (exc[b + j - 3] + exc[b + j + 3]) * 0.11459156
                                         + (exc[b + j - 1] + exc[b + j + 1]) * 0.59738597;
                        fixedGain *= 0.5;
                    }
                }
                for (int j = 0; j < 108; j++)
                {
                    int idx = Math.Max(0, 108 * s + 216 - lag + j);
                    Sub[324 + 108 * s + j] = fixedGain * exc[5 + j] + pitchGain * Sub[idx];
                }
            }
            Array.Copy(Sub, 324 + 108, Sub, 0, 324);
            for (int s = 0; s < 4; s++)
            {
                for (int j = 0; j < 12; j++) _rc[j] += delta[j];
                Synth(12 * s, s < 3 ? 1 : 33);
            }
        }
    }

    /// <summary>A version-1 MicroTalk stream (NHL 2004's, or NHL 06's after <see cref="ToNhl2004"/>) as samples.</summary>
    public static (short[] Samples, int Rate)? Decode(byte[] s)
    {
        if (s.Length < 16 || s[0] != 'S' || s[1] != 'C' || s[2] != 'H' || s[3] != 'l') return null;
        if (Version(s, out int headerSize, out _) >= 2 || headerSize < 12 || headerSize > s.Length) return null;
        int rate = HeaderTag(s, headerSize, 0x84) is int r and > 0 ? r : 22050;
        int total = HeaderTag(s, headerSize, 0x85) ?? int.MaxValue;
        var dec = new Decoder();
        var output = new List<short>();
        int p = headerSize;
        while (p + 8 <= s.Length)
        {
            string tag = System.Text.Encoding.ASCII.GetString(s, p, 4);
            int size = BinaryPrimitives.ReadInt32LittleEndian(s.AsSpan(p + 4));
            if (size < 8 || p + size > s.Length) return null;
            if (tag == "SCEl") break;
            if (tag == "SCDl")
            {
                int samples = BinaryPrimitives.ReadInt32LittleEndian(s.AsSpan(p + 8));
                int offset = BinaryPrimitives.ReadInt32LittleEndian(s.AsSpan(p + 12));
                if (offset < 0 || p + 16 + offset + 1 > p + size) return null;
                var br = new BitReader(s, p + 16 + offset + 1, p + size);  // the bit reader starts over per block
                for (int done = 0; done < samples; done += FrameSamples)
                {
                    dec.Frame(br);
                    for (int i = 0; i < Math.Min(FrameSamples, samples - done); i++)
                        output.Add((short)Math.Clamp(Math.Round(dec.Sub[324 + i], MidpointRounding.AwayFromZero), -32768, 32767));
                }
            }
            p += size;
        }
        return ([.. output.Take(total)], rate);
    }

    private static int? HeaderTag(byte[] s, int headerSize, byte wanted)
    {
        int p = 12, end = Math.Min(s.Length, headerSize);
        while (p < end)
        {
            byte tag = s[p++];
            if (tag == 0xFF) break;
            if (tag is 0xFC or 0xFD or 0xFE) continue;
            if (p >= end) break;
            int len = s[p++];
            if (tag == wanted && len is > 0 and <= 4)
            {
                int v = 0;
                for (int i = 0; i < len; i++) v = v << 8 | s[p + i];
                return v;
            }
            p += len;
        }
        return null;
    }

    // ------------------------------------------------------------------ encoding

    private const int HuffThreshold = 24, InnGainSig = 64, BitRate = 37000;  // NHL 2004's names: about 300 bytes per 1296 samples at 20 kHz
    private const double InnGainBase = 1.068;
    private static readonly double[] InnGains = BuildInnGains();

    private static double[] BuildInnGains()
    {
        var g = new double[64];
        g[0] = InnGainSig;
        for (int i = 1; i < 64; i++) g[i] = g[i - 1] * InnGainBase;
        return g;
    }

    // utkencode.c huffman_models: (bits, count) for -13..+13
    private static readonly (int Bits, int Count)[][] Huffman =
    [
        [(16255, 16), (8063, 15), (3967, 14), (1919, 13), (895, 12), (383, 11), (127, 10), (63, 8), (31, 7), (15, 6),
         (7, 5), (3, 4), (2, 2), (0, 2), (1, 2), (11, 4), (23, 5), (47, 6), (95, 7), (191, 8), (639, 10), (1407, 11),
         (2943, 12), (6015, 13), (12159, 14), (24447, 15), (49023, 16)],
        [(8127, 15), (4031, 14), (1983, 13), (959, 12), (447, 11), (191, 10), (63, 9), (31, 7), (15, 6), (7, 5), (3, 4),
         (1, 3), (2, 3), (0, 2), (6, 3), (5, 3), (11, 4), (23, 5), (47, 6), (95, 7), (319, 9), (703, 10), (1471, 11),
         (3007, 12), (6079, 13), (12223, 14), (24511, 15)],
    ];

    /// <summary>LSB-first bit writer; the bits are kept as (value, count) until written out.</summary>
    private sealed class BitWriter
    {
        public readonly List<(int Value, int Count)> Parts = [];
        public int Count;

        public void Write(int value, int n)
        {
            Parts.Add((value & ((1 << n) - 1), n));
            Count += n;
        }

        public void Append(BitWriter other)
        {
            Parts.AddRange(other.Parts);
            Count += other.Count;
        }

        public void WriteTo(List<byte> output)
        {
            ulong acc = 0;
            int bits = 0;
            foreach (var (v, n) in Parts)
            {
                acc |= (ulong)v << bits;
                bits += n;
                while (bits >= 8)
                {
                    output.Add((byte)acc);
                    acc >>= 8;
                    bits -= 8;
                }
            }
            if (bits > 0) output.Add((byte)acc);
        }
    }

    private static int Round(double x) => (int)(x >= 0 ? x + 0.5 : x - 0.5);

    private static double[] FindRc(double[] x, int o)
    {
        var r = new double[13];
        for (int i = 0; i < 13; i++)
            for (int j = 0; j < FrameSamples - i; j++) r[i] += x[o + j] * x[o + j + i];
        double[] k = new double[12], a = new double[12], xv = new double[12];
        if (Math.Abs(r[0]) <= 1 / 32768.0) return k;
        a[0] = 1;
        double e = r[0];
        xv[0] = r[1] / r[0];
        for (int i = 1; i < 12; i++)
        {
            double u = 0;
            for (int j = 0; j < i; j++) u += a[j] * r[i - j];
            k[i - 1] = -u / e;
            e += u * k[i - 1];
            if (Math.Abs(e) <= 1 / 32768.0) return new double[12];
            var tmp = a[..i];
            a[i] = 0;
            for (int j = 1; j <= i; j++) a[j] += k[i - 1] * tmp[i - j];
            double m = r[i + 1];
            for (int j = 0; j < i; j++) m -= xv[j] * r[i - j];
            m /= e;
            xv[i] = 0;
            for (int j = 0; j <= i; j++) xv[j] += m * a[i - j];
        }
        k[11] = -xv[11];
        return k;
    }

    private static double[] RcToLpcForward(double[] k)
    {
        var a = new double[13];
        a[0] = 1;
        for (int i = 1; i < 13; i++)
        {
            var tmp = a[..i];
            a[i] = 0;
            for (int j = 1; j <= i; j++) a[j] += k[i - 1] * tmp[i - j];
        }
        var lpc = new double[12];
        for (int i = 1; i < 13; i++) lpc[i - 1] = -a[i];
        return lpc;
    }

    private static int Quantize(double v, int from, int count)
    {
        int best = 0;
        double bestD = Math.Abs(v - RcTable[from]);
        for (int i = 1; i < count; i++)
        {
            double d = Math.Abs(v - RcTable[from + i]);
            if (d < bestD) { bestD = d; best = i; }
        }
        return best;
    }

    private static double Interpolated(double[] x, int o, int i) =>
        (x[o + i - 1] + x[o + i + 1]) * .5973859429 - (x[o + i - 3] + x[o + i + 3]) * .1145915613 + (x[o + i - 5] + x[o + i + 5]) * .0180326793;

    private static double InterpolationError(int a, int z, double[] x, int o)
    {
        double err = 0;
        for (int i = 1 - a; i < Sub; i += 2)
        {
            double d = z != 0 ? x[o + i] : Interpolated(x, o, i) - x[o + i];
            err += d * d;
        }
        return err;
    }

    private static (BitWriter Bits, double[] Out, double Error) EncodeHuffman(double[] inn, int o, int pow, int a, int z)
    {
        double gain = InnGains[pow] * (z != 0 ? 1.0 : 0.5);
        var bw = new BitWriter();
        bw.Write(pow | a << 6 | z << 7, 8);
        var values = new int[Sub];
        var output = new double[Sub];
        double err = 0;
        for (int i = a; i < Sub; i += 2)
        {
            values[i] = Round(Math.Clamp(inn[o + i] / gain, -13.0, 13.0));
            output[i] = gain * values[i];
            err += (output[i] - inn[o + i]) * (output[i] - inn[o + i]);
        }
        var zeros = new int[Sub];
        int counter = 0;
        for (int i = Sub - 2 - a; i >= 0; i -= 2)  // the decoder's off-by-one for a = 1 (utkencode.c)
        {
            counter = values[i] == 0 ? counter + 1 : 0;
            zeros[i] = counter;
        }
        int model = 0;
        for (int i = a; i < Sub;)
            if (zeros[i] >= 7)
            {
                int n = Math.Min(zeros[i], 70);
                if (model == 0) bw.Write(255 | (n - 7) << 8, 14);
                else bw.Write(127 | (n - 7) << 7, 13);
                model = 0;
                i += n * 2;
            }
            else
            {
                int v = values[i];
                bw.Write(Huffman[model][13 + v].Bits, Huffman[model][13 + v].Count);
                model = v < -1 || v > 1 ? 1 : 0;
                i += 2;
            }
        return (bw, output, err);
    }

    private static (BitWriter Bits, double[] Out, double Error) EncodeTriangular(double[] inn, int o, int pow, int a, int z)
    {
        double gain = 2.0 * InnGains[pow] * (z != 0 ? 1.0 : 0.5);
        var bw = new BitWriter();
        bw.Write(pow | a << 6 | z << 7, 8);
        var output = new double[Sub];
        double err = 0;
        for (int i = a; i < Sub; i += 2)
        {
            int v = Round(Math.Clamp(inn[o + i] / gain, -1.0, 1.0));
            if (v > 0) bw.Write(3, 2);
            else if (v < 0) bw.Write(1, 2);
            else bw.Write(0, 1);
            output[i] = gain * v;
            err += (output[i] - inn[o + i]) * (output[i] - inn[o + i]);
        }
        return (bw, output, err);
    }

    /// <summary>inn[o-5 .. o+113): the innovation with 5 zeros on each side; replaced by what the decoder will rebuild.</summary>
    private static void EncodeInnovation(BitWriter bw, double[] inn, int o, bool huffman, int target)
    {
        int a = 0, z = 1;
        double best = InterpolationError(0, 1, inn, o);
        foreach (var (ta, tz) in new[] { (1, 1), (0, 0), (1, 0) })
        {
            double e = InterpolationError(ta, tz, inn, o);
            if (e < best) { best = e; a = ta; z = tz; }
        }
        for (int i = a; i < Sub; i += 2)  // a weak low pass before keeping every other sample
            inn[o + i] = (z != 0 ? 1.0 : 0.5) * (inn[o + i] + (inn[o + i - 1] + inn[o + i + 1]) * 0.6189590521549956
                                                  + (inn[o + i - 3] + inn[o + i + 3]) * -0.1633990749076792
                                                  + (inn[o + i - 5] + inn[o + i + 5]) * 0.05858453198856907);
        (BitWriter Bits, double[] Out, double Error) chosen = (new BitWriter(), new double[Sub], 0);
        if (huffman)
        {
            double peak = 0;
            for (int i = a; i < Sub; i += 2) peak = Math.Max(peak, Math.Abs(inn[o + i]));
            int minPow = 62;
            while (minPow >= 0 && !(InnGains[minPow] * (z != 0 ? 1.0 : 0.5) * 13.5 < peak)) minPow--;
            minPow = Math.Min(minPow + 1, 63);  // louder than the largest gain: clipped rather than nothing
            int bestD = int.MaxValue;
            for (int p = minPow; p < 64; p++)
            {
                var enc = EncodeHuffman(inn, o, p, a, z);
                int d = Math.Abs(enc.Bits.Count - target);
                if (d < bestD) { bestD = d; chosen = enc; }
            }
        }
        else
        {
            double bestE = double.MaxValue;
            for (int p = 0; p < 64; p++)
            {
                var enc = EncodeTriangular(inn, o, p, a, z);
                if (enc.Error < bestE) { bestE = enc.Error; chosen = enc; }
            }
        }
        bw.Append(chosen.Bits);
        Array.Copy(chosen.Out, 0, inn, o, Sub);
        for (int i = 1 - a; i < Sub; i += 2)  // the other half, as the decoder rebuilds it
            inn[o + i] = z != 0 ? 0 : Interpolated(inn, o, i);
    }

    private static List<BitWriter> EncodeFrames(short[] samples, int rate)
    {
        var input = new double[12 + FrameSamples];
        var acb = new double[324 + FrameSamples];
        var prevRc = new double[12];
        int target = Round((double)BitRate * FrameSamples / rate / 4) - 18;
        var frames = new List<BitWriter>();
        for (int f = 0; f < samples.Length; f += FrameSamples)
        {
            var bw = new BitWriter();
            if (f == 0)
            {
                bw.Write(1, 1);                                   // halved innovation
                bw.Write(32 - HuffThreshold, 4);
                bw.Write(InnGainSig / 8 - 1, 4);
                bw.Write(Round((InnGainBase - 1.04) * 1000), 6);
            }
            for (int i = 0; i < FrameSamples; i++) input[12 + i] = f + i < samples.Length ? samples[f + i] : 0;
            var rc = FindRc(input, 12);
            bool huffman = false;
            for (int i = 0; i < 4; i++)
            {
                int idx = 1 + Quantize(rc[i], 1, 63);
                bw.Write(idx, 6);
                rc[i] = RcTable[idx];
                if (i == 0 && idx < HuffThreshold) huffman = true;
            }
            for (int i = 4; i < 12; i++)
            {
                int idx = Quantize(rc[i], 16, 32);
                bw.Write(idx, 5);
                rc[i] = RcTable[16 + idx];
            }
            var cur = (double[])prevRc.Clone();
            for (int s = 0; s < 4; s++)
            {
                for (int j = 0; j < 12; j++) cur[j] += (rc[j] - prevRc[j]) / 4;
                var lpc = RcToLpcForward(cur);
                int n = s < 3 ? 12 : 396;
                for (int k = 0; k < n; k++)
                {
                    int at = 12 + 12 * s + k;
                    double pred = 0;
                    for (int j = 0; j < 12; j++) pred += lpc[j] * input[at - 1 - j];
                    acb[324 + 12 * s + k] = input[at] - pred;
                }
            }
            Array.Copy(input, FrameSamples, input, 0, 12);
            prevRc = cur;
            for (int s = 0; s < 4; s++)
            {
                int e0 = 324 + Sub * s;
                int lag = 108;
                double bestCorr = 0;
                for (int l = 108; l < 324; l++)
                {
                    double c = 0;
                    for (int j = 0; j < Sub; j++) c += acb[e0 + j] * acb[e0 + j - l];
                    if (c > bestCorr) { bestCorr = c; lag = l; }
                }
                double energy = 0;
                for (int j = 0; j < Sub; j++) energy += acb[e0 + j - lag] * acb[e0 + j - lag];
                double gain;
                if (energy >= 1 / 32768.0) gain = Math.Clamp(bestCorr / energy, 0.0, 1.0);
                else { lag = 108; gain = 0; }
                bw.Write(lag - 108, 8);
                int gi = Round(gain * 15);
                bw.Write(gi, 4);
                gain = gi / 15.0;
                var inn = new double[5 + Sub + 5];
                for (int j = 0; j < Sub; j++) inn[5 + j] = acb[e0 + j] - gain * acb[e0 + j - lag];
                EncodeInnovation(bw, inn, 5, huffman, target);
                for (int j = 0; j < Sub; j++) acb[e0 + j] = inn[5 + j] + gain * acb[e0 + j - lag];
            }
            Array.Copy(acb, FrameSamples, acb, 0, 324);
            frames.Add(bw);
        }
        return frames;
    }

    private static byte[] Tag(byte tag, int value)
    {
        int n = value <= 0xFF ? 1 : value <= 0xFFFF ? 2 : value <= 0xFFFFFF ? 3 : 4;
        var b = new byte[2 + n];
        b[0] = tag;
        b[1] = (byte)n;
        for (int i = 0; i < n; i++) b[2 + i] = (byte)(value >> 8 * (n - 1 - i));
        return b;
    }

    /// <summary>Samples as an NHL 2004 play-by-play stream (SCHl, MicroTalk, version 1), padded to 256 bytes.</summary>
    public static byte[] Encode(short[] samples, int rate)
    {
        var frames = EncodeFrames(samples, rate);
        var head = new List<byte>();
        head.AddRange("PT\0\0"u8.ToArray());
        head.AddRange([0x06, 0x01, 0x65, 0xFD]);
        head.AddRange(Tag(0x80, 1));
        head.AddRange(Tag(0x85, samples.Length));
        head.AddRange(Tag(0x84, rate));
        head.AddRange(Tag(0xA0, 0x04));
        head.Add(0xFF);
        while ((8 + head.Count) % 4 != 0) head.Add(0);
        var output = new List<byte>();
        output.AddRange("SCHl"u8.ToArray());
        output.AddRange(BitConverter.GetBytes(8 + head.Count));
        output.AddRange(head);

        var groups = new List<List<BitWriter>>();
        for (int i = 0; i < frames.Count;)
        {
            int n = groups.Count == 0 ? 4 : 3;
            groups.Add(frames.Skip(i).Take(n).ToList());
            i += n;
        }
        output.AddRange("SCCl"u8.ToArray());
        output.AddRange(BitConverter.GetBytes(12));
        output.AddRange(BitConverter.GetBytes(groups.Count));
        int left = samples.Length;
        for (int g = 0; g < groups.Count; g++)
        {
            int n = Math.Min(left, groups[g].Count * FrameSamples);
            left -= n;
            var body = new List<byte> { (byte)(g == 0 ? 1 : 0) };
            var bw = new BitWriter();
            foreach (var fr in groups[g]) bw.Append(fr);
            bw.WriteTo(body);
            int size = 16 + body.Count;
            size += -size & 3;
            var block = new byte[size];
            "SCDl"u8.CopyTo(block);
            BinaryPrimitives.WriteInt32LittleEndian(block.AsSpan(4), size);
            BinaryPrimitives.WriteInt32LittleEndian(block.AsSpan(8), n);
            body.CopyTo(block, 16);
            output.AddRange(block);
        }
        output.AddRange("SCEl"u8.ToArray());
        output.AddRange(BitConverter.GetBytes(8));
        while (output.Count % 256 != 0) output.Add(0);
        return [.. output];
    }
}
