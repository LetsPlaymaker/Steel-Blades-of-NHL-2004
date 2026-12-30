using System.Buffers.Binary;
using System.Text;

namespace SteelBlades.Core.Archives;

public sealed record VivEntry(string Name, long Offset, long Size);

/// <summary>
/// Reader for EA "BIGF" archives (.viv/.big): a big-endian table of (offset, size, name)
/// followed by the file data. NHL 2004 stores its entries uncompressed.
/// </summary>
public sealed class VivArchive : IDisposable
{
    private readonly FileStream _stream;
    public IReadOnlyList<VivEntry> Entries { get; }

    private VivArchive(FileStream stream, List<VivEntry> entries)
    {
        _stream = stream;
        Entries = entries;
    }

    public static VivArchive Open(string path)
    {
        var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20);
        try
        {
            Span<byte> header = stackalloc byte[16];
            fs.ReadExactly(header);
            if (!header[..4].SequenceEqual("BIGF"u8)) throw new InvalidDataException($"'{path}' is not a BIGF archive.");
            int count = checked((int)BinaryPrimitives.ReadUInt32BigEndian(header[8..]));
            int tableEnd = checked((int)BinaryPrimitives.ReadUInt32BigEndian(header[12..]));
            if (count < 0 || tableEnd < 16 || tableEnd > fs.Length) throw new InvalidDataException($"'{path}': bad BIGF header.");

            var table = new byte[tableEnd - 16];
            fs.ReadExactly(table);
            var entries = new List<VivEntry>(count);
            int p = 0;
            for (int i = 0; i < count; i++)
            {
                if (p + 9 > table.Length) throw new InvalidDataException($"'{path}': table truncated at entry {i}.");
                long offset = BinaryPrimitives.ReadUInt32BigEndian(table.AsSpan(p));
                long size = BinaryPrimitives.ReadUInt32BigEndian(table.AsSpan(p + 4));
                p += 8;
                int end = Array.IndexOf(table, (byte)0, p);
                if (end < 0) throw new InvalidDataException($"'{path}': unterminated name at entry {i}.");
                var name = Encoding.Latin1.GetString(table, p, end - p);
                p = end + 1;
                if (offset + size > fs.Length) throw new InvalidDataException($"'{path}': entry '{name}' points past the end.");
                entries.Add(new VivEntry(name, offset, size));
            }
            return new VivArchive(fs, entries);
        }
        catch
        {
            fs.Dispose();
            throw;
        }
    }

    /// <summary>Entries of an archive held in memory (archives nested in other archives).</summary>
    public static List<VivEntry> Parse(ReadOnlySpan<byte> data)
    {
        if (data.Length < 16 || !(data[..4].SequenceEqual("BIGF"u8) || data[..4].SequenceEqual("BIG4"u8)))
            throw new InvalidDataException("Not a BIGF archive.");
        int count = checked((int)BinaryPrimitives.ReadUInt32BigEndian(data[8..]));
        var entries = new List<VivEntry>(count);
        int p = 16;
        for (int i = 0; i < count; i++)
        {
            if (p + 9 > data.Length) throw new InvalidDataException($"BIGF table truncated at entry {i}.");
            long offset = BinaryPrimitives.ReadUInt32BigEndian(data[p..]);
            long size = BinaryPrimitives.ReadUInt32BigEndian(data[(p + 4)..]);
            p += 8;
            int end = data[p..].IndexOf((byte)0);
            if (end < 0) throw new InvalidDataException($"BIGF: unterminated name at entry {i}.");
            var name = Encoding.Latin1.GetString(data.Slice(p, end));
            p += end + 1;
            if (offset + size > data.Length) throw new InvalidDataException($"BIGF: entry '{name}' points past the end.");
            entries.Add(new VivEntry(name, offset, size));
        }
        return entries;
    }

    public byte[] Read(VivEntry entry)
    {
        using var ms = new MemoryStream((int)entry.Size);
        CopyTo(entry, ms);
        return ms.ToArray();
    }

    public void CopyTo(VivEntry entry, Stream destination)
    {
        _stream.Position = entry.Offset;
        var buffer = new byte[Math.Min(entry.Size, 1 << 20)];
        long left = entry.Size;
        while (left > 0)
        {
            int n = _stream.Read(buffer, 0, (int)Math.Min(buffer.Length, left));
            if (n == 0) throw new EndOfStreamException($"Unexpected end of archive in '{entry.Name}'.");
            destination.Write(buffer, 0, n);
            left -= n;
        }
    }

    /// <summary>Entry name as a safe relative path (no rooted or parent components).</summary>
    public static string SafeRelativePath(string name)
    {
        var parts = name.Replace('/', '\\').Split('\\', StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length == 0 || parts.Any(p => p is "." or ".." || p.Contains(':')))
            throw new InvalidDataException($"Unsafe archive entry name '{name}'.");
        return Path.Combine(parts);
    }

    public void Dispose() => _stream.Dispose();
}
