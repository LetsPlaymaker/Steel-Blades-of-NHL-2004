using System.Buffers.Binary;
using System.Numerics;
using System.Text;

namespace SteelBlades.Core.Data;

/// <summary>
/// A whole TDB database for rewriting tables (see <see cref="Tdb"/> for the format). Layout per table:
/// 40-byte header (+8 record length, +20 capacity u16, +22 record count u16, +28 field count),
/// 16 bytes per field, then capacity × record length bytes. The file header lists each table's
/// offset (relative to the end of the list) and holds the file size at +8. Checksums: see
/// <see cref="Tdb.FixChecksums"/> (the 4 bytes before each table header here belong to the previous
/// table or the directory; the file's last 4 bytes are the last table's).
/// </summary>
public sealed class TdbFile
{
    public sealed class Table
    {
        public required string Name { get; init; }
        public required byte[] Header { get; init; }           // 40 bytes
        public required byte[] FieldBytes { get; init; }       // 16 per field
        public required IReadOnlyList<TdbField> Fields { get; init; }
        public required int RecordLength { get; init; }
        public required int Capacity { get; set; }
        public required List<byte[]> Records { get; set; }

        public TdbField Field(string name) => Fields.First(f => f.Name == name);
        public bool Has(string name) => Fields.Any(f => f.Name == name);

        public object Get(byte[] record, TdbField f)
        {
            if (f.Type == 0)
            {
                var s = record.AsSpan(f.BitOffset / 8, f.BitLength / 8);
                int z = s.IndexOf((byte)0);
                return Encoding.Latin1.GetString(z < 0 ? s : s[..z]).Trim();
            }
            var v = new BigInteger(record, isUnsigned: true, isBigEndian: false);
            long x = (long)((v >> f.BitOffset) & ((BigInteger.One << f.BitLength) - 1));
            if (f.Type == 2 && (x >> (f.BitLength - 1)) != 0) x -= 1L << f.BitLength;
            return x;
        }

        public long Number(byte[] record, string field) => (long)Get(record, Field(field));
        public string Text(byte[] record, string field) => (string)Get(record, Field(field));

        /// <summary>A record built from values by field name (numbers clamped to the field's range, text cut to fit).</summary>
        public byte[] Make(IReadOnlyDictionary<string, object> values)
        {
            var rec = new byte[RecordLength];
            var v = BigInteger.Zero;
            foreach (var f in Fields)
            {
                if (!values.TryGetValue(f.Name, out var value)) continue;
                if (f.Type == 0)
                {
                    var text = Encoding.Latin1.GetBytes((string)value);
                    int max = f.BitLength / 8 - 1;
                    text.AsSpan(0, Math.Min(max, text.Length)).CopyTo(rec.AsSpan(f.BitOffset / 8));
                    continue;
                }
                long n = Convert.ToInt64(value);
                long lo = f.Type == 2 ? -(1L << (f.BitLength - 1)) : 0, hi = f.Type == 2 ? (1L << (f.BitLength - 1)) - 1 : (1L << f.BitLength) - 1;
                n = Math.Clamp(n, lo, hi);
                v |= (new BigInteger(n) & ((BigInteger.One << f.BitLength) - 1)) << f.BitOffset;
            }
            var bits = v.ToByteArray(isUnsigned: true, isBigEndian: false);
            // text bytes were placed directly; numbers never overlap them
            for (int i = 0; i < Math.Min(bits.Length, rec.Length); i++) rec[i] |= bits[i];
            return rec;
        }
    }

    private readonly byte[] _header;
    /// <summary>Bytes after the last table (4 in NHL 2004's files; not a plain CRC, the game does not check it).</summary>
    private byte[] _trailer = [];
    public List<Table> Tables { get; } = [];

    private TdbFile(byte[] header) => _header = header;

    public Table this[string name] => Tables.First(t => t.Name == name);
    public bool Contains(string name) => Tables.Any(t => t.Name == name);

    public static TdbFile Parse(byte[] d)
    {
        if (d.Length < 0x18 || d[0] != (byte)'D' || d[1] != (byte)'B') throw new InvalidDataException("Not a TDB database.");
        int n = BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(0x10));
        int tableBase = 0x18 + 8 * n;
        var file = new TdbFile(d[..0x18]);
        var list = new List<(int Offset, string Name)>();
        for (int i = 0; i < n; i++)
            list.Add((tableBase + BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(0x1C + 8 * i)), Encoding.Latin1.GetString(d, 0x18 + 8 * i, 4)));
        foreach (var (o, name) in list)
        {
            int recLen = BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(o + 8));
            int cap = BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(o + 20)), count = BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(o + 22));
            int nf = d[o + 28];
            var fields = new List<TdbField>();
            for (int f = 0; f < nf; f++)
            {
                int p = o + 40 + 16 * f;
                fields.Add(new(Encoding.Latin1.GetString(d, p + 8, 4), BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(p)),
                    BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(p + 4)), BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(p + 12))));
            }
            int data = o + 40 + 16 * nf;
            file._trailer = d[Math.Min(d.Length, data + cap * recLen)..];
            file.Tables.Add(new Table
            {
                Name = name, Header = d[o..(o + 40)], FieldBytes = d[(o + 40)..data], Fields = fields, RecordLength = recLen,
                Capacity = cap, Records = [.. Enumerable.Range(0, count).Select(r => d[(data + r * recLen)..(data + (r + 1) * recLen)])],
            });
        }
        return file;
    }

    public byte[] ToBytes()
    {
        using var ms = new MemoryStream();
        int n = Tables.Count;
        ms.Write(_header);
        var dir = new byte[8 * n];
        ms.Write(dir);
        int tableBase = 0x18 + 8 * n;
        for (int i = 0; i < n; i++)
        {
            var t = Tables[i];
            t.Capacity = Math.Max(t.Capacity, t.Records.Count);
            if (t.Capacity > ushort.MaxValue) throw new InvalidOperationException($"TDB {t.Name}: too many records.");
            Encoding.Latin1.GetBytes(t.Name, dir.AsSpan(8 * i, 4));
            BinaryPrimitives.WriteInt32LittleEndian(dir.AsSpan(8 * i + 4), (int)ms.Position - tableBase);
            var header = (byte[])t.Header.Clone();
            BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(20), (ushort)t.Capacity);
            BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(22), (ushort)t.Records.Count);
            ms.Write(header);
            ms.Write(t.FieldBytes);
            foreach (var r in t.Records) ms.Write(r);
            ms.Write(new byte[(t.Capacity - t.Records.Count) * t.RecordLength]);
        }
        ms.Write(_trailer);
        var bytes = ms.ToArray();
        dir.CopyTo(bytes, 0x18);
        BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(8), bytes.Length);
        Tdb.FixChecksums(bytes);
        return bytes;
    }
}
