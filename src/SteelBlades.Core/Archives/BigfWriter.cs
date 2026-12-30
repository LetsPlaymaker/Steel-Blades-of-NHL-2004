using System.Buffers.Binary;
using System.Text;

namespace SteelBlades.Core.Archives;

/// <summary>A file to put into a BIGF archive: its name, size and a callback that writes its bytes.</summary>
public sealed record BigfItem(string Name, long Size, Action<Stream> Write)
{
    public static BigfItem Of(string name, byte[] bytes) => new(name, bytes.Length, s => s.Write(bytes));
}

/// <summary>Writes EA "BIGF" archives (.viv) the way NHL 2004 has them: big-endian header and table, aligned data.</summary>
public static class BigfWriter
{
    public static void Write(Stream output, IReadOnlyList<BigfItem> items, int align = 128)
    {
        int headerLen = 16 + items.Sum(i => 8 + Encoding.Latin1.GetByteCount(i.Name) + 1);
        long pos = Align(headerLen, align);
        var offsets = new long[items.Count];
        for (int i = 0; i < items.Count; i++)
        {
            offsets[i] = pos;
            pos = Align(pos + items[i].Size, align);
        }
        var header = new byte[Align(headerLen, align)];
        "BIGF"u8.CopyTo(header);
        BinaryPrimitives.WriteUInt32BigEndian(header.AsSpan(4), checked((uint)pos));
        BinaryPrimitives.WriteUInt32BigEndian(header.AsSpan(8), (uint)items.Count);
        BinaryPrimitives.WriteUInt32BigEndian(header.AsSpan(12), (uint)headerLen);
        int p = 16;
        for (int i = 0; i < items.Count; i++)
        {
            BinaryPrimitives.WriteUInt32BigEndian(header.AsSpan(p), checked((uint)offsets[i]));
            BinaryPrimitives.WriteUInt32BigEndian(header.AsSpan(p + 4), checked((uint)items[i].Size));
            p += 8 + Encoding.Latin1.GetBytes(items[i].Name, header.AsSpan(p + 8)) + 1;
        }
        output.Write(header);
        long at = header.Length;
        for (int i = 0; i < items.Count; i++)
        {
            Pad(output, offsets[i] - at);
            long start = output.Position;
            items[i].Write(output);
            if (output.Position - start != items[i].Size) throw new InvalidOperationException($"BIGF: '{items[i].Name}' size mismatch.");
            at = offsets[i] + items[i].Size;
        }
        Pad(output, pos - at);
    }

    public static byte[] ToBytes(IReadOnlyList<BigfItem> items, int align = 128)
    {
        using var ms = new MemoryStream();
        Write(ms, items, align);
        return ms.ToArray();
    }

    private static long Align(long v, int a) => (v + a - 1) / a * a;

    private static void Pad(Stream s, long n)
    {
        if (n < 0) throw new InvalidOperationException("BIGF: overlapping data.");
        Span<byte> zero = stackalloc byte[128];
        while (n > 0)
        {
            int k = (int)Math.Min(n, zero.Length);
            s.Write(zero[..k]);
            n -= k;
        }
    }
}
