using System.Buffers.Binary;
using System.Numerics;
using System.Text;

namespace SteelBlades.Core.Data;

/// <summary>A field of a TDB table: 4-character name, type (0 text, 2 signed, 3 unsigned), bit position and width.</summary>
public sealed record TdbField(string Name, int Type, int BitOffset, int BitLength);

/// <summary>A table: its fields and the values of each record (string or long).</summary>
public sealed record TdbTable(string Name, IReadOnlyList<TdbField> Fields, IReadOnlyList<IReadOnlyDictionary<string, object>> Records);

/// <summary>
/// Reader for EA's TDB databases in NHL 2004-2006 for the PC ("DB" 00 08, little-endian).
/// A record is one little-endian integer; bit offsets count from its lowest bit.
/// Tables used here: SPBT (player bios: FNME, LNME, ART_ = portrait number), STEA (teams).
/// </summary>
public static class Tdb
{
    private static readonly uint[] CrcTable = MakeCrcTable();

    private static uint[] MakeCrcTable()
    {
        var t = new uint[256];
        for (uint i = 0; i < 256; i++)
        {
            uint c = i << 24;
            for (int k = 0; k < 8; k++) c = (c & 0x80000000) != 0 ? (c << 1) ^ 0x04C11DB7 : c << 1;
            t[i] = c;
        }
        return t;
    }

    /// <summary>The game's CRC-32 (polynomial 04C11DB7, most significant bit first, start FFFFFFFF, no final xor).</summary>
    public static uint Crc(ReadOnlySpan<byte> data)
    {
        uint c = 0xFFFFFFFF;
        foreach (var b in data) c = (c << 8) ^ CrcTable[(c >> 24) ^ b];
        return c;
    }

    /// <summary>
    /// Recomputes the checksums the game checks when it opens a database (a wrong one and the database
    /// does not load): file header (+0x14, over its first 20 bytes), table directory (4 bytes after it),
    /// each table's 32-byte header (4 bytes after it) and its fields + records (4 bytes after them; the
    /// last table's is the file's final word).
    /// </summary>
    public static void FixChecksums(Span<byte> d)
    {
        BinaryPrimitives.WriteUInt32LittleEndian(d[0x14..], Crc(d[..0x14]));
        int n = BinaryPrimitives.ReadInt32LittleEndian(d[0x10..]);
        int tableBase = 0x18 + 8 * n;
        BinaryPrimitives.WriteUInt32LittleEndian(d[tableBase..], Crc(d[0x18..tableBase]));
        for (int i = 0; i < n; i++)
        {
            int o = tableBase + BinaryPrimitives.ReadInt32LittleEndian(d[(0x1C + 8 * i)..]);
            BinaryPrimitives.WriteUInt32LittleEndian(d[(o + 36)..], Crc(d.Slice(o + 4, 32)));
            int recLen = BinaryPrimitives.ReadInt32LittleEndian(d[(o + 8)..]);
            int cap = BinaryPrimitives.ReadUInt16LittleEndian(d[(o + 20)..]);
            int end = o + 40 + 16 * d[o + 28] + cap * recLen;
            BinaryPrimitives.WriteUInt32LittleEndian(d[end..], Crc(d[(o + 40)..end]));
        }
    }

    /// <summary>Sets a number field of one record in place (call <see cref="FixChecksums"/> afterwards).</summary>
    public static void SetNumber(Span<byte> d, string table, int record, string field, long value)
    {
        int n = BinaryPrimitives.ReadInt32LittleEndian(d[0x10..]);
        int tableBase = 0x18 + 8 * n;
        for (int i = 0; i < n; i++)
        {
            if (Encoding.Latin1.GetString(d.Slice(0x18 + 8 * i, 4)) != table) continue;
            int o = tableBase + BinaryPrimitives.ReadInt32LittleEndian(d[(0x1C + 8 * i)..]);
            int recLen = BinaryPrimitives.ReadInt32LittleEndian(d[(o + 8)..]);
            int count = BinaryPrimitives.ReadUInt16LittleEndian(d[(o + 22)..]);
            int nFields = d[o + 28];
            if (record < 0 || record >= count) throw new ArgumentOutOfRangeException(nameof(record));
            int p = o + 40;
            for (int f = 0; f < nFields; f++, p += 16)
            {
                if (Encoding.Latin1.GetString(d.Slice(p + 8, 4)) != field) continue;
                int bitOffset = BinaryPrimitives.ReadInt32LittleEndian(d[(p + 4)..]);
                int bitLength = BinaryPrimitives.ReadInt32LittleEndian(d[(p + 12)..]);
                var rec = d.Slice(o + 40 + nFields * 16 + record * recLen, recLen);
                var v = new BigInteger(rec, isUnsigned: true, isBigEndian: false);
                var mask = ((BigInteger.One << bitLength) - 1) << bitOffset;
                var bits = new BigInteger(value) & ((BigInteger.One << bitLength) - 1);
                v = (v & ~mask & ((BigInteger.One << (recLen * 8)) - 1)) | (bits << bitOffset);
                rec.Clear();
                v.TryWriteBytes(rec, out _, isUnsigned: true, isBigEndian: false);
                return;
            }
            throw new InvalidDataException($"TDB {table}: no field {field}.");
        }
        throw new InvalidDataException($"TDB: no table {table}.");
    }

    public static Dictionary<string, TdbTable> Read(ReadOnlySpan<byte> d, params string[] only)
    {
        if (d.Length < 0x18 || d[0] != (byte)'D' || d[1] != (byte)'B') throw new InvalidDataException("Not a TDB database.");
        int n = BinaryPrimitives.ReadInt32LittleEndian(d[0x10..]);
        int tableBase = 0x18 + 8 * n;
        var result = new Dictionary<string, TdbTable>(StringComparer.Ordinal);
        for (int i = 0; i < n; i++)
        {
            var name = Encoding.Latin1.GetString(d.Slice(0x18 + 8 * i, 4));
            if (only.Length > 0 && !only.Contains(name)) continue;
            int o = tableBase + BinaryPrimitives.ReadInt32LittleEndian(d[(0x1C + 8 * i)..]);
            int recLen = BinaryPrimitives.ReadInt32LittleEndian(d[(o + 8)..]);
            int count = BinaryPrimitives.ReadUInt16LittleEndian(d[(o + 22)..]);
            int nFields = d[o + 28];
            var fields = new List<TdbField>(nFields);
            int p = o + 40;
            for (int f = 0; f < nFields; f++, p += 16)
                fields.Add(new(Encoding.Latin1.GetString(d.Slice(p + 8, 4)), BinaryPrimitives.ReadInt32LittleEndian(d[p..]),
                    BinaryPrimitives.ReadInt32LittleEndian(d[(p + 4)..]), BinaryPrimitives.ReadInt32LittleEndian(d[(p + 12)..])));
            var records = new List<IReadOnlyDictionary<string, object>>(count);
            for (int r = 0; r < count; r++)
            {
                var rec = d.Slice(p + r * recLen, recLen);
                var value = new BigInteger(rec, isUnsigned: true, isBigEndian: false);
                var row = new Dictionary<string, object>(fields.Count, StringComparer.Ordinal);
                foreach (var f in fields)
                {
                    if (f.Type == 0)
                    {
                        var s = rec.Slice(f.BitOffset / 8, f.BitLength / 8);
                        int z = s.IndexOf((byte)0);
                        row[f.Name] = Encoding.Latin1.GetString(z < 0 ? s : s[..z]).Trim();
                        continue;
                    }
                    long v = (long)((value >> f.BitOffset) & ((BigInteger.One << f.BitLength) - 1));
                    if (f.Type == 2 && f.BitLength < 64 && (v >> (f.BitLength - 1)) != 0) v -= 1L << f.BitLength;
                    row[f.Name] = v;
                }
                records.Add(row);
            }
            result[name] = new TdbTable(name, fields, records);
        }
        return result;
    }
}
