using System.Text;

namespace SteelBlades.Core.Iso;

/// <summary>A file entry inside an ISO 9660 image.</summary>
public sealed record IsoEntry(string Path, long Size, uint Lba);

/// <summary>
/// Minimal read-only ISO 9660 reader with Joliet support. Reads the directory tree
/// once and streams file contents without mounting the image. Takes plain 2048-byte images
/// (.iso) and raw MODE1/2352 images (.bin of a .bin/.cue pair).
/// </summary>
public sealed class IsoImage : IDisposable
{
    private const int SectorSize = 2048;
    private const int RawSectorSize = 2352;
    private const int RawHeader = 16;
    private readonly FileStream _stream;
    private readonly bool _raw;
    private readonly Dictionary<string, IsoEntry> _byPath = new(StringComparer.OrdinalIgnoreCase);

    public string ImagePath { get; }
    public string VolumeId { get; }
    public IReadOnlyCollection<IsoEntry> Entries => _byPath.Values;

    private IsoImage(string path)
    {
        ImagePath = path;
        _stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 16);
        _raw = IsRaw(_stream);
        byte[]? primary = null, joliet = null;
        for (uint lba = 16; ; lba++)
        {
            var d = ReadSectors(lba, 1);
            if (Encoding.ASCII.GetString(d, 1, 5) != "CD001") break;
            if (d[0] == 1) primary = d;
            if (d[0] == 2 && d[88] == 0x25 && d[89] == 0x2F && d[90] is 0x40 or 0x43 or 0x45) joliet = d;
            if (d[0] == 255) break;
        }
        if (primary is null) throw new InvalidDataException($"'{path}' is not an ISO 9660 image.");
        VolumeId = Encoding.ASCII.GetString(primary, 40, 32).Trim();
        var vd = joliet ?? primary;
        var enc = joliet is null ? Encoding.Latin1 : Encoding.BigEndianUnicode;
        Walk(BitConverter.ToUInt32(vd, 156 + 2), BitConverter.ToUInt32(vd, 156 + 10), "", enc, 0);
    }

    public static IsoImage Open(string path) => new(path);

    /// <summary>Reads only the volume id, without walking the tree.</summary>
    public static string? TryReadVolumeId(string path)
    {
        try
        {
            using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            var d = new byte[SectorSize];
            fs.Seek(IsRaw(fs) ? 16L * RawSectorSize + RawHeader : 16L * SectorSize, SeekOrigin.Begin);
            fs.ReadExactly(d);
            return d[0] == 1 && Encoding.ASCII.GetString(d, 1, 5) == "CD001"
                ? Encoding.ASCII.GetString(d, 40, 32).Trim() : null;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }

    /// <summary>A raw CD image starts with the sector sync pattern 00 FF×10 00.</summary>
    private static bool IsRaw(FileStream fs)
    {
        Span<byte> sync = stackalloc byte[12];
        fs.Seek(0, SeekOrigin.Begin);
        if (fs.Read(sync) < 12 || sync[0] != 0 || sync[11] != 0) return false;
        for (int i = 1; i < 11; i++) if (sync[i] != 0xFF) return false;
        return true;
    }

    public IsoEntry? Find(string path) =>
        _byPath.GetValueOrDefault(Normalize(path));

    public IEnumerable<IsoEntry> Under(string directory)
    {
        var prefix = Normalize(directory).TrimEnd('/') + "/";
        return _byPath.Values.Where(e => e.Path.StartsWith(prefix, StringComparison.OrdinalIgnoreCase));
    }

    public void CopyTo(IsoEntry entry, Stream destination)
    {
        lock (_stream)
        {
            if (_raw)
            {
                // Sector by sector: each 2048 bytes of user data sit inside a 2352-byte sector.
                long remaining = entry.Size;
                for (uint lba = entry.Lba; remaining > 0; lba++)
                {
                    var sector = ReadSectors(lba, 1);
                    int n = (int)Math.Min(SectorSize, remaining);
                    destination.Write(sector, 0, n);
                    remaining -= n;
                }
                return;
            }
            _stream.Seek((long)entry.Lba * SectorSize, SeekOrigin.Begin);
            var buffer = new byte[1 << 20];
            long left = entry.Size;
            while (left > 0)
            {
                int n = _stream.Read(buffer, 0, (int)Math.Min(buffer.Length, left));
                if (n <= 0) throw new EndOfStreamException($"Image truncated while reading {entry.Path}.");
                destination.Write(buffer, 0, n);
                left -= n;
            }
        }
    }

    /// <summary>A seekable read-only view of one file (e.g. to open a large zip inside the image without copying it).</summary>
    public Stream OpenRead(IsoEntry entry) => new EntryStream(this, entry);

    private int ReadAt(IsoEntry entry, long position, Span<byte> buffer)
    {
        long left = entry.Size - position;
        if (left <= 0) return 0;
        int want = (int)Math.Min(buffer.Length, left);
        lock (_stream)
        {
            if (!_raw)
            {
                _stream.Seek((long)entry.Lba * SectorSize + position, SeekOrigin.Begin);
                return _stream.Read(buffer[..want]);
            }
            int within = (int)(position % SectorSize);
            want = Math.Min(want, SectorSize - within);
            _stream.Seek((entry.Lba + position / SectorSize) * RawSectorSize + RawHeader + within, SeekOrigin.Begin);
            return _stream.Read(buffer[..want]);
        }
    }

    private sealed class EntryStream(IsoImage image, IsoEntry entry) : Stream
    {
        private long _position;
        public override bool CanRead => true;
        public override bool CanSeek => true;
        public override bool CanWrite => false;
        public override long Length => entry.Size;
        public override long Position { get => _position; set => _position = Math.Clamp(value, 0, entry.Size); }
        public override int Read(byte[] buffer, int offset, int count) => Read(buffer.AsSpan(offset, count));
        public override int Read(Span<byte> buffer)
        {
            int total = 0;
            while (total < buffer.Length)
            {
                int n = image.ReadAt(entry, _position, buffer[total..]);
                if (n <= 0) break;
                total += n;
                _position += n;
            }
            return total;
        }
        public override long Seek(long offset, SeekOrigin origin) => Position = origin switch
        {
            SeekOrigin.Begin => offset,
            SeekOrigin.Current => _position + offset,
            _ => entry.Size + offset,
        };
        public override void Flush() { }
        public override void SetLength(long value) => throw new NotSupportedException();
        public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
    }

    public byte[] ReadAll(IsoEntry entry)
    {
        using var ms = new MemoryStream((int)entry.Size);
        CopyTo(entry, ms);
        return ms.ToArray();
    }

    private static string Normalize(string p) => "/" + p.Replace('\\', '/').Trim('/');

    private byte[] ReadSectors(uint lba, int count)
    {
        var d = new byte[count * SectorSize];
        if (_raw)
        {
            for (int i = 0; i < count; i++)
            {
                _stream.Seek((lba + i) * (long)RawSectorSize + RawHeader, SeekOrigin.Begin);
                _stream.ReadExactly(d, i * SectorSize, SectorSize);
            }
            return d;
        }
        _stream.Seek((long)lba * SectorSize, SeekOrigin.Begin);
        _stream.ReadExactly(d);
        return d;
    }

    private void Walk(uint lba, uint size, string path, Encoding enc, int depth)
    {
        if (depth > 32) throw new InvalidDataException("Directory tree too deep.");
        var data = ReadSectors(lba, (int)((size + SectorSize - 1) / SectorSize));
        int i = 0;
        while (i < size)
        {
            int len = data[i];
            if (len == 0) { i = (i / SectorSize + 1) * SectorSize; continue; }
            uint elba = BitConverter.ToUInt32(data, i + 2);
            uint esize = BitConverter.ToUInt32(data, i + 10);
            byte flags = data[i + 25];
            int nameLen = data[i + 32];
            bool special = nameLen == 1 && data[i + 33] <= 1;
            if (!special)
            {
                var name = enc.GetString(data, i + 33, nameLen);
                int semi = name.IndexOf(';');
                if (semi >= 0) name = name[..semi];
                var full = path + "/" + name;
                if ((flags & 2) != 0) Walk(elba, esize, full, enc, depth + 1);
                else _byPath[full] = new IsoEntry(full, esize, elba);
            }
            i += len;
        }
    }

    public void Dispose() => _stream.Dispose();
}
