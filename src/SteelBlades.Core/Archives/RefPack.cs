namespace SteelBlades.Core.Archives;

/// <summary>
/// EA's RefPack (LZ77) compression, used by NHL 2004-2006 for files inside .viv/.big archives
/// and for whole archives. Headers 10 FB / 11 FB (24-bit size) and 90 FB / 91 FB (32-bit size).
/// </summary>
public static class RefPack
{
    public static bool IsCompressed(ReadOnlySpan<byte> data) =>
        data.Length > 5 && data[1] == 0xFB && (data[0] & 0x7E) == 0x10;

    /// <summary>Returns the data unpacked if it is RefPack-compressed, otherwise unchanged.</summary>
    public static byte[] Unwrap(byte[] data) => IsCompressed(data) ? Decompress(data) : data;

    /// <summary>
    /// A valid RefPack stream without compression (literal runs only): the game unpacks it like any
    /// other, so rebuilt files keep the form the game expects.
    /// </summary>
    public static byte[] Store(ReadOnlySpan<byte> data)
    {
        if (data.Length >= 1 << 24) throw new ArgumentException("RefPack.Store: at most 16 MiB.");
        var output = new byte[5 + data.Length + data.Length / 112 + 2];
        output[0] = 0x10; output[1] = 0xFB;
        output[2] = (byte)(data.Length >> 16); output[3] = (byte)(data.Length >> 8); output[4] = (byte)data.Length;
        int o = 5, p = 0;
        while (data.Length - p >= 4)
        {
            int n = Math.Min(112, (data.Length - p) / 4 * 4);
            output[o++] = (byte)(0xE0 + (n - 4) / 4);
            data.Slice(p, n).CopyTo(output.AsSpan(o));
            o += n; p += n;
        }
        output[o++] = (byte)(0xFC + (data.Length - p));
        data[p..].CopyTo(output.AsSpan(o));
        o += data.Length - p;
        return output[..o];
    }

    public static byte[] Decompress(ReadOnlySpan<byte> src)
    {
        if (!IsCompressed(src)) throw new InvalidDataException("Not RefPack data.");
        int n = (src[0] & 0x80) != 0 ? 4 : 3;
        int p = 2;
        if ((src[0] & 0x01) != 0) p += n;  // compressed size, not needed
        int size = 0;
        for (int i = 0; i < n; i++) size = (size << 8) | src[p + i];
        p += n;
        var dst = new byte[size];
        int o = 0;
        try
        {
            while (p < src.Length)
            {
                int b0 = src[p], lit, len, dist;
                if (b0 < 0x80)
                {
                    int b1 = src[p + 1];
                    lit = b0 & 3; len = ((b0 & 0x1C) >> 2) + 3; dist = ((b0 & 0x60) << 3) + b1 + 1;
                    p += 2;
                }
                else if (b0 < 0xC0)
                {
                    int b1 = src[p + 1], b2 = src[p + 2];
                    lit = b1 >> 6; len = (b0 & 0x3F) + 4; dist = ((b1 & 0x3F) << 8) + b2 + 1;
                    p += 3;
                }
                else if (b0 < 0xE0)
                {
                    int b1 = src[p + 1], b2 = src[p + 2], b3 = src[p + 3];
                    lit = b0 & 3; len = ((b0 & 0x0C) << 6) + b3 + 5; dist = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1;
                    p += 4;
                }
                else if (b0 < 0xFC)
                {
                    lit = ((b0 & 0x1F) << 2) + 4;
                    src.Slice(p + 1, lit).CopyTo(dst.AsSpan(o));
                    p += 1 + lit; o += lit;
                    continue;
                }
                else
                {
                    lit = b0 & 3;
                    src.Slice(p + 1, lit).CopyTo(dst.AsSpan(o));
                    o += lit;
                    break;
                }
                src.Slice(p, lit).CopyTo(dst.AsSpan(o));
                p += lit; o += lit;
                if (dist > o) throw new InvalidDataException("RefPack: reference before the start.");
                for (int i = 0; i < len; i++, o++) dst[o] = dst[o - dist];
            }
        }
        catch (Exception e) when (e is IndexOutOfRangeException or ArgumentException)
        {
            throw new InvalidDataException("RefPack data is damaged.", e);
        }
        if (o != size) throw new InvalidDataException($"RefPack: {o} of {size} bytes unpacked.");
        return dst;
    }
}
