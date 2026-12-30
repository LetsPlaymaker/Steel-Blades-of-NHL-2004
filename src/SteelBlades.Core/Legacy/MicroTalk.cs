using System.Buffers.Binary;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// EA MicroTalk (UTK) streams of NHL 06 in the form NHL 2004 plays (player report 28.12.2026: Malone, Fleury
/// "scratch" and cannot be understood).
///
/// NHL 06's speech streams (SCHl, PT header version 2, PC) use MicroTalk "with PCM blocks": every frame starts
/// with a marker byte (0xEE: raw 16-bit samples follow the frame and overwrite part of its output) and ends on a
/// byte boundary. NHL 2004's streams (version 1) have no PCM blocks: the frames' bits run on inside an SCDl
/// block. Read the other way, the bits are garbage (decoded: thousands of clipped samples per name).
///
/// <see cref="ToNhl2004"/> repacks the frames bit for bit without the markers and the PCM patches. A patch only
/// overwrites output samples (the decoder's pitch history and synthesis filter are taken before it), so
/// dropping it changes those samples alone: checked with vgmstream, 2-3 patches per name, the rest of the
/// decoded name identical.
///
/// The frame syntax (bit reader, header, reflection coefficients, subframes, excitation codebooks) follows
/// vgmstream's utkdec.c (ISC licence), which decodes it; only the parsing is needed here.
/// Prototype and checks: tools\scripts\utk.py.
/// </summary>
public static partial class MicroTalk
{
    private const int FrameSamples = 432;

    // utkdec.c utk_codebooks: two Huffman models, index = next 8 bits
    private static readonly byte[] CodebookNormalRows = [17, 21, 18, 25, 17, 22, 18, 0, 17, 21, 18, 26, 17, 22, 18, 2];
    private static readonly byte[] CodebookLargeRows = [23, 27, 24, 1, 23, 28, 24, 3, 23, 27, 24, 1, 23, 28, 24, 3];
    private static readonly byte[][] Codebooks = BuildCodebooks();

    // utkdec.c utk_commands: (next model, code size); a pulse for commands above 3
    private static readonly (int Next, int Size)[] Commands =
    [
        (1, 8), (1, 7), (0, 8), (0, 7), (0, 2), (0, 2), (0, 2), (0, 3), (0, 3), (1, 4), (1, 4), (1, 3), (1, 3), (1, 5), (1, 5),
        (1, 4), (1, 4), (1, 6), (1, 6), (1, 5), (1, 5), (1, 7), (1, 7), (1, 6), (1, 6), (1, 8), (1, 8), (1, 7), (1, 7),
    ];

    private static byte[][] BuildCodebooks()
    {
        byte[] normal = new byte[256], large = new byte[256];
        byte[] normalRow = [4, 6, 5, 9, 4, 6, 5, 13, 4, 6, 5, 10, 4, 6, 5];
        for (int r = 0; r < 16; r++)
        {
            Array.Copy(normalRow, 0, normal, r * 16, 15);
            if (r % 2 == 1) normal[r * 16 + 7] = 14;  // the rows alternate 13 / 14 at position 7
            normal[r * 16 + 15] = CodebookNormalRows[r];
            byte[] largeRow = [4, 11, 7, 15, 4, 12, 8, (byte)(r % 2 == 0 ? 19 : 20), 4, 11, 7, 16, 4, 12, 8];
            Array.Copy(largeRow, 0, large, r * 16, 15);
            large[r * 16 + 15] = CodebookLargeRows[r];
        }
        return [normal, large];
    }

    /// <summary>utkdec.c's LSB-first bit reader over one block; reads 0 past the end.</summary>
    private sealed class BitReader(byte[] data, int start, int end)
    {
        public int Pos = start;
        private uint _value;
        private int _count;
        public List<(int Value, int Bits)>? Log;

        public byte Byte() => Pos < end ? data[Pos++] : (byte)(Pos++ * 0);

        public void Init()
        {
            if (_count == 0)
            {
                _value = Byte();
                _count = 8;
            }
        }

        public int Peek(int n) => (int)(_value & ((1u << n) - 1));

        public int Read(int n)
        {
            int ret = Peek(n);
            Log?.Add((ret, n));
            _value >>= n;
            _count -= n;
            if (_count < 8)
            {
                _value |= (uint)Byte() << _count;
                _count += 8;
            }
            return ret;
        }

        public void Realign()
        {
            Pos--;  // as utkdec.c: the byte read ahead is given back, the bits left over are dropped
            _count = 0;
            _value = 0;
        }
    }

    private sealed class Parser
    {
        private bool _parsed, _reduced;
        private int _threshold;

        private void Excitation(BitReader br, bool multipulse, int stride)
        {
            int i = 0;
            if (multipulse)
            {
                int model = 0;
                while (i < 108)
                {
                    int cmd = Codebooks[model][br.Peek(8)];
                    model = Commands[cmd].Next;
                    br.Read(Commands[cmd].Size);
                    if (cmd > 3) i += stride;
                    else if (cmd > 1)
                    {
                        int count = 7 + br.Read(6);
                        if (i + count * stride > 108) count = (108 - i) / stride;
                        i += count * stride;
                    }
                    else
                    {
                        while (br.Read(1) != 0) { }
                        br.Read(1);
                        i += stride;
                    }
                }
            }
            else
                while (i < 108)
                {
                    br.Read((br.Peek(2) & 1) == 0 ? 1 : 2);
                    i += stride;
                }
        }

        /// <summary>Reads the bits of one frame (utkdec.c decode_frame_main without the synthesis).</summary>
        public void Frame(BitReader br)
        {
            br.Init();
            if (!_parsed)
            {
                _reduced = br.Read(1) == 1;
                _threshold = 32 - br.Read(4);
                br.Read(4);  // base gain
                br.Read(6);  // base multiplier
                _parsed = true;
            }
            bool multipulse = false;
            for (int i = 0; i < 12; i++)
            {
                int idx = br.Read(i < 4 ? 6 : 5);
                if (i == 0) multipulse = idx < _threshold;
            }
            for (int s = 0; s < 4; s++)
            {
                br.Read(8);  // pitch lag
                br.Read(4);  // pitch gain
                br.Read(6);  // fixed gain index
                if (!_reduced)
                    Excitation(br, multipulse, 1);
                else
                {
                    br.Read(1);  // align
                    br.Read(1);  // zero flag
                    Excitation(br, multipulse, 2);
                }
            }
        }
    }

    /// <summary>The PT header's version tag (0x80), or -1. <paramref name="headerSize"/>: the SCHl chunk's size.</summary>
    private static int Version(byte[] s, out int headerSize, out int versionAt)
    {
        headerSize = BinaryPrimitives.ReadInt32LittleEndian(s.AsSpan(4));
        versionAt = -1;
        int p = 12, end = Math.Min(s.Length, headerSize);
        while (p < end)
        {
            byte tag = s[p++];
            if (tag == 0xFF) break;
            if (tag is 0xFC or 0xFD or 0xFE) continue;
            if (p >= end) break;
            int len = s[p++];
            if (tag == 0x80 && len == 1)
            {
                versionAt = p;
                return s[p];
            }
            p += len;
        }
        return -1;
    }

    /// <summary>
    /// The stream as NHL 2004 plays it: frames without PCM blocks, PT version 1. A stream that has no PCM blocks
    /// (version below 2) only gets version 1. Null if it is not a SCHl stream that can be read.
    /// </summary>
    public static byte[]? ToNhl2004(byte[] s, out int droppedSamples)
    {
        droppedSamples = 0;
        if (s.Length < 16 || s[0] != 'S' || s[1] != 'C' || s[2] != 'H' || s[3] != 'l') return null;
        int version = Version(s, out int headerSize, out int versionAt);
        if (headerSize < 12 || headerSize > s.Length || versionAt < 0) return null;
        var header = s.AsSpan(0, headerSize).ToArray();
        header[versionAt] = 1;
        if (version < 2)
        {
            var copy = (byte[])s.Clone();
            copy[versionAt] = 1;
            return copy;
        }

        var parser = new Parser();
        var output = new List<byte>(s.Length);
        output.AddRange(header);
        int p = headerSize;
        while (p + 8 <= s.Length)
        {
            string tag = System.Text.Encoding.ASCII.GetString(s, p, 4);
            int size = BinaryPrimitives.ReadInt32LittleEndian(s.AsSpan(p + 4));
            if (size < 8 || p + size > s.Length) return null;
            if (tag != "SCDl")
            {
                output.AddRange(s.AsSpan(p, size).ToArray());
                p += size;
                if (tag == "SCEl") return output.ToArray();
                continue;
            }
            if (size < 17) return null;
            int samples = BinaryPrimitives.ReadInt32LittleEndian(s.AsSpan(p + 8));
            int offset = BinaryPrimitives.ReadInt32LittleEndian(s.AsSpan(p + 12));
            int dataStart = p + 16 + offset;
            if (offset < 0 || dataStart + 1 > p + size) return null;
            // one byte before the frames (0x01 in both games), kept
            var body = new List<byte> { s[dataStart] };
            var br = new BitReader(s, dataStart + 1, p + size);
            ulong acc = 0;
            int bits = 0;
            for (int done = 0; done < samples; done += FrameSamples)
            {
                bool patch = br.Byte() == 0xEE;
                br.Log = [];
                parser.Frame(br);
                br.Realign();
                if (patch)
                {
                    br.Byte();
                    br.Byte();  // offset in the frame
                    int count = (short)(br.Byte() << 8 | br.Byte());
                    if (count < 0 || count > FrameSamples) return null;
                    br.Pos += 2 * count;
                    droppedSamples += count;
                }
                foreach (var (value, n) in br.Log)
                {
                    acc |= (ulong)value << bits;
                    bits += n;
                    while (bits >= 8)
                    {
                        body.Add((byte)acc);
                        acc >>= 8;
                        bits -= 8;
                    }
                }
                if (br.Pos > p + size + 2) return null;  // ran past the block: not this format
            }
            if (bits > 0) body.Add((byte)acc);
            acc = 0;
            bits = 0;
            int blockSize = 16 + body.Count;
            blockSize += -blockSize & 3;
            var block = new byte[blockSize];
            "SCDl"u8.CopyTo(block);
            BinaryPrimitives.WriteInt32LittleEndian(block.AsSpan(4), blockSize);
            BinaryPrimitives.WriteInt32LittleEndian(block.AsSpan(8), samples);
            body.CopyTo(block, 16);
            output.AddRange(block);
            p += size;
        }
        return null;  // no SCEl
    }
}
