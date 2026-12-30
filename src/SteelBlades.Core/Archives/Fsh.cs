using System.Buffers.Binary;
using System.Text;

namespace SteelBlades.Core.Archives;

/// <summary>A decoded picture: 32-bit pixels, B G R A byte order, rows top to bottom.</summary>
public sealed record Bgra32(int Width, int Height, byte[] Pixels);

/// <summary>An image in an EA FSH texture bank.</summary>
public sealed record FshEntry(string Name, int Offset);

/// <summary>
/// EA FSH texture banks. NHL 2004 writes "SHPI" (little-endian directory of 4-character names,
/// 16-byte image header); NHL 05/06 write "ShpF" (big-endian directory with offset, size and a
/// zero-terminated name; 32-byte image header). Formats: 0x7D (BGRA 8888), 0x60/0x61/0x62 (DXT1/3/5).
/// </summary>
public static class Fsh
{
    public static List<FshEntry> Entries(ReadOnlySpan<byte> d)
    {
        var list = new List<FshEntry>();
        if (d.Length >= 16 && d[..4].SequenceEqual("SHPI"u8))
        {
            int n = BinaryPrimitives.ReadInt32LittleEndian(d[8..]);
            for (int i = 0; i < n; i++)
                list.Add(new(Encoding.Latin1.GetString(d.Slice(16 + 8 * i, 4)), BinaryPrimitives.ReadInt32LittleEndian(d[(20 + 8 * i)..])));
            return list;
        }
        if (d.Length >= 16 && d[..4].SequenceEqual("ShpF"u8))
        {
            int n = BinaryPrimitives.ReadInt32BigEndian(d[8..]);
            int p = 16;
            for (int i = 0; i < n; i++)
            {
                int off = BinaryPrimitives.ReadInt32BigEndian(d[p..]);
                int end = d[(p + 8)..].IndexOf((byte)0);
                if (end < 0) throw new InvalidDataException("FSH: unterminated name.");
                list.Add(new(Encoding.Latin1.GetString(d.Slice(p + 8, end)), off));
                p += 8 + end + 1;
            }
            return list;
        }
        throw new InvalidDataException("Not an FSH texture bank.");
    }

    public static Bgra32 Decode(ReadOnlySpan<byte> d, FshEntry entry)
    {
        int o = entry.Offset;
        int code = d[o];
        int w, h, px;
        if (d[..4].SequenceEqual("ShpF"u8))
        {
            w = BinaryPrimitives.ReadInt32LittleEndian(d[(o + 24)..]);
            h = BinaryPrimitives.ReadInt32LittleEndian(d[(o + 28)..]);
            px = o + 32;
        }
        else
        {
            w = BinaryPrimitives.ReadUInt16LittleEndian(d[(o + 4)..]);
            h = BinaryPrimitives.ReadUInt16LittleEndian(d[(o + 6)..]);
            px = o + 16;
        }
        if (w <= 0 || h <= 0 || w > 4096 || h > 4096) throw new InvalidDataException($"FSH '{entry.Name}': bad size {w}x{h}.");
        var outPx = new byte[w * h * 4];
        switch (code)
        {
            case 0x7D:
                d.Slice(px, w * h * 4).CopyTo(outPx);
                break;
            case 0x60 or 0x61 or 0x62:
                DecodeDxt(d[px..], w, h, code, outPx);
                break;
            default:
                throw new InvalidDataException($"FSH '{entry.Name}': format 0x{code:X2} not supported.");
        }
        return new Bgra32(w, h, outPx);
    }

    /// <summary>
    /// An NHL 2004 SHPI bank with image <paramref name="name"/> replaced by <paramref name="img"/> at that
    /// picture's own size (DXT1/DXT3 like the old one, mips down to 8 pixels). The other images and the
    /// attachments after the replaced one (comment, name) are kept; offsets and sizes are rewritten.
    /// </summary>
    public static byte[] Resized(byte[] bank, string name, Bgra32 img)
    {
        int idx = Entries(bank).FindIndex(e => e.Name == name);
        if (idx < 0) throw new InvalidDataException($"FSH: no image '{name}'.");
        return Resized(bank, idx, img);
    }

    /// <summary>As <see cref="Resized(byte[], string, Bgra32)"/>, the <paramref name="idx"/>-th image (banks whose images share a name).</summary>
    public static byte[] Resized(byte[] bank, int idx, Bgra32 img)
    {
        var entries = Entries(bank);
        if (!bank.AsSpan(0, 4).SequenceEqual("SHPI"u8)) throw new InvalidDataException("FSH: only SHPI banks can be rewritten.");
        if (idx < 0 || idx >= entries.Count) throw new InvalidDataException($"FSH: no image {idx}.");
        string name = entries[idx].Name;
        int start = entries[idx].Offset, code = bank[start];
        if (code is not (0x60 or 0x61)) throw new InvalidDataException($"FSH '{name}': format 0x{code:X2} cannot be rewritten.");
        int end = idx + 1 < entries.Count ? entries[idx + 1].Offset : bank.Length;
        // the image record and its attachments: each block's 24-bit "next" offset is relative to its start
        int next = bank[start + 1] | bank[start + 2] << 8 | bank[start + 3] << 16;
        int oldPixelsEnd = next == 0 ? end : start + next;
        int mips = 0;
        for (int s = Math.Min(img.Width, img.Height); s > 8 && mips < 15; s /= 2) mips++;
        var pixels = Dxt.EncodeWithMips(img, code, mips);
        var header = bank.AsSpan(start, 16).ToArray();
        int newNext = next == 0 ? 0 : 16 + pixels.Length;
        header[1] = (byte)newNext; header[2] = (byte)(newNext >> 8); header[3] = (byte)(newNext >> 16);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(4), (ushort)img.Width);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(6), (ushort)img.Height);
        header[15] = (byte)((header[15] & 0x0F) | mips << 4);
        using var ms = new MemoryStream();
        ms.Write(bank, 0, start);
        ms.Write(header);
        ms.Write(pixels);
        ms.Write(bank, oldPixelsEnd, bank.Length - oldPixelsEnd);
        var output = ms.ToArray();
        int delta = output.Length - bank.Length;
        BinaryPrimitives.WriteInt32LittleEndian(output.AsSpan(4), output.Length);
        for (int i = idx + 1; i < entries.Count; i++)
            BinaryPrimitives.WriteInt32LittleEndian(output.AsSpan(20 + 8 * i), entries[i].Offset + delta);
        return output;
    }

    private static void DecodeDxt(ReadOnlySpan<byte> s, int w, int h, int code, byte[] dst)
    {
        int blockBytes = code == 0x60 ? 8 : 16;
        Span<int> c = stackalloc int[16];  // 4 colours × (r, g, b, a)
        Span<byte> alpha = stackalloc byte[16];
        int p = 0;
        for (int by = 0; by < h; by += 4)
            for (int bx = 0; bx < w; bx += 4, p += blockBytes)
            {
                var block = s.Slice(p, blockBytes);
                var col = code == 0x60 ? block : block[8..];
                int c0 = BinaryPrimitives.ReadUInt16LittleEndian(col), c1 = BinaryPrimitives.ReadUInt16LittleEndian(col[2..]);
                Rgb565(c0, c, 0);
                Rgb565(c1, c, 4);
                bool fourColour = code != 0x60 || c0 > c1;
                for (int k = 0; k < 3; k++)
                {
                    c[8 + k] = fourColour ? (2 * c[k] + c[4 + k]) / 3 : (c[k] + c[4 + k]) / 2;
                    c[12 + k] = fourColour ? (c[k] + 2 * c[4 + k]) / 3 : 0;
                }
                c[3] = c[7] = c[11] = 255;
                c[15] = fourColour ? 255 : 0;
                uint idx = BinaryPrimitives.ReadUInt32LittleEndian(col[4..]);
                if (code == 0x61)
                    for (int i = 0; i < 16; i++) alpha[i] = (byte)(((block[i / 2] >> (4 * (i & 1))) & 15) * 17);
                else if (code == 0x62)
                {
                    int a0 = block[0], a1 = block[1];
                    ulong bits = 0;
                    for (int i = 0; i < 6; i++) bits |= (ulong)block[2 + i] << (8 * i);
                    for (int i = 0; i < 16; i++)
                    {
                        int k = (int)((bits >> (3 * i)) & 7);
                        alpha[i] = (byte)(k == 0 ? a0 : k == 1 ? a1
                            : a0 > a1 ? ((8 - k) * a0 + (k - 1) * a1) / 7
                            : k == 6 ? 0 : k == 7 ? 255 : ((6 - k) * a0 + (k - 1) * a1) / 5);
                    }
                }
                for (int i = 0; i < 16; i++)
                {
                    int x = bx + (i & 3), y = by + (i >> 2);
                    if (x >= w || y >= h) continue;
                    int k = (int)((idx >> (2 * i)) & 3) * 4, q = (y * w + x) * 4;
                    dst[q] = (byte)c[k + 2];
                    dst[q + 1] = (byte)c[k + 1];
                    dst[q + 2] = (byte)c[k];
                    dst[q + 3] = code == 0x60 ? (byte)c[k + 3] : alpha[i];
                }
            }
    }

    private static void Rgb565(int v, Span<int> c, int at)
    {
        c[at] = ((v >> 11) & 31) * 255 / 31;
        c[at + 1] = ((v >> 5) & 63) * 255 / 63;
        c[at + 2] = (v & 31) * 255 / 31;
    }
}
