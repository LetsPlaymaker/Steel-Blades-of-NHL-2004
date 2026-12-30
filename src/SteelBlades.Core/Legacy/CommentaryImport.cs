using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text.Json;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// Player names from NHL 06's play-by-play bank, added to NHL 2004's (docs\10-nachfolger-import.md, "Kommentar").
///
/// Both games have Jim Hughson as play-by-play voice. NHL 2004 knows only the names of its own roster; the
/// players of the converted seasons that came later (Zherdev, Ryder, Tootoo, Malone, Vermette ...) were
/// recorded for NHL 2005/06 under the same person number (SPBT.AUDI) they have in the later games. NHL 07
/// (Crosby, Ovechkin) has another announcer and is not used.
///
/// The bank: pbp\audpbpe.big holds EA audio streams (SCHl, MicroTalk, 256-byte aligned) and
/// required\audmisc\audpbpe.idx lists them: a header of 22 numbers (highest type, the record count of types
/// 1..20, the total), records of 16 bytes sorted by key (type &lt;&lt; 24 | number, detail length, detail
/// offset, offset in the .big) and their details. A name's detail: u16 0, u16 number, u8 2, u8 takes,
/// u16 0, u32 length in 256-byte blocks, per take (u8 0, u8 offset in blocks, u8 category, u8 variant), then
/// the bit masks of the categories and of the variants. NHL 2004 names use category 0 (and 1 for a few);
/// NHL 06 has 0, 2, 5, 6 and 8. Only category 0 is taken: the speaking style most NHL 2004 names have alone.
/// Names below 800 are type 1, the others type 3, as in NHL 2004. NHL 06's streams (header version 2,
/// 18 kHz) use MicroTalk with PCM blocks, which NHL 2004 cannot read (names scratched, player report 28.12.2026):
/// <see cref="MicroTalk.ToNhl2004"/> repacks them into NHL 2004's form. NHL 2004's
/// banks already mix sample rates (20 kHz play-by-play, default rate elsewhere), each stream names its own.
/// </summary>
public static class CommentaryImport
{
    public const string BigPath = @"pbp\audpbpe.big";
    public const string IdxPath = @"required\audmisc\audpbpe.idx";
    public const string Nhl06Big = @"audio\speech\audpbpe.big";
    public const string Nhl06Idx = @"audio\speech\audpbpe.idx";
    private const int HeaderInts = 22, Record = 16, Block = 256;

    private static string Dir(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "commentary");
    private static string ListPath(Install.Workspace ws) => Path.Combine(Dir(ws), "commentary.json");

    private sealed record Entry(uint Key, int DetailLength, int DetailOffset, uint BigOffset);

    private static List<Entry> Records(byte[] idx)
    {
        int count = BinaryPrimitives.ReadInt32LittleEndian(idx.AsSpan(4 * (HeaderInts - 1)));
        var list = new List<Entry>(count);
        for (int i = 0; i < count; i++)
        {
            var r = idx.AsSpan(4 * HeaderInts + Record * i);
            list.Add(new(BinaryPrimitives.ReadUInt32LittleEndian(r), BinaryPrimitives.ReadInt32LittleEndian(r[4..]),
                         BinaryPrimitives.ReadInt32LittleEndian(r[8..]), BinaryPrimitives.ReadUInt32LittleEndian(r[12..])));
        }
        return list;
    }

    /// <summary>Number → the name record of a bank (types 1 and 3).</summary>
    private static Dictionary<int, Entry> Names(byte[] idx)
    {
        var names = new Dictionary<int, Entry>();
        foreach (var e in Records(idx))
            if (e.Key >> 24 is 1 or 3) names.TryAdd((int)(e.Key & 0xFFFFFF), e);
        return names;
    }

    /// <summary>The names NHL 06's bank has (for <see cref="CommentaryNames.Voices"/>).</summary>
    public static HashSet<long> Bank06(byte[] idx06) => [.. Names(idx06).Keys.Select(k => (long)k)];

    /// <summary>How many names NHL 06 added (0: NHL 06 not among the sources).</summary>
    public static int Added(Install.Workspace ws) => Read(ws)?.Added ?? 0;

    private sealed record Written(int Added, Dictionary<string, string> Files);

    private static Written? Read(Install.Workspace ws)
    {
        // A list of an older import (another layout, Files missing) counts as none: the import is redone anyway.
        try { return File.Exists(ListPath(ws)) && JsonSerializer.Deserialize<Written>(File.ReadAllText(ListPath(ws))) is { Files: not null } w ? w : null; }
        catch (Exception e) when (e is JsonException or IOException or NotSupportedException) { return null; }
    }

    /// <summary>The extended bank's files (<see cref="Run"/>), for the converted seasons.</summary>
    public static Install.OverlayFile[] Overlay(Install.Workspace ws)
    {
        if (Read(ws) is not { } written) return [];
        var files = new List<Install.OverlayFile>();
        foreach (var (path, sha) in written.Files)
        {
            var full = Path.Combine(Dir(ws), Path.GetFileName(path));
            if (!File.Exists(full)) return [];
            files.Add(Install.OverlayFile.FromFile(path, full, sha, "legacy:commentary"));
        }
        return [.. files];
    }

    /// <summary>The names the converted seasons' bank has: NHL 2004's, with NHL 06's if <see cref="Run"/> added some.</summary>
    public static HashSet<long> FinalBank(Install.Workspace ws)
    {
        var extended = Path.Combine(Dir(ws), "audpbpe.idx");
        var idx = Read(ws) is not null && File.Exists(extended) ? extended : Path.Combine(ws.BaseDir, IdxPath);
        return CommentaryNames.Bank(File.ReadAllBytes(idx));
    }

    // ---------------------------------------------------------------- coverage, for the launcher

    /// <summary>How many of a season's dressed NHL players the announcer names, and those he does not (top lines first).</summary>
    public sealed record Coverage(int Named, int Players, string[] Missing);

    private static string CoveragePath(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "commentary-coverage.json");

    /// <summary>Writes the coverage of each season (<paramref name="seasons"/>: name, roster database) with <paramref name="bank"/>.</summary>
    public static void WriteCoverage(Install.Workspace ws, IEnumerable<(string Season, byte[] Tdb)> seasons, HashSet<long> bank)
    {
        var result = new Dictionary<string, Coverage>();
        foreach (var (season, tdb) in seasons)
        {
            var dressed = DressedNhl(tdb);
            var missing = dressed.Where(p => !bank.Contains(p.Audi)).OrderBy(p => p.Line).Select(p => p.Name).Distinct().ToArray();
            result[season] = new(dressed.Count(p => bank.Contains(p.Audi)), dressed.Count, missing);
        }
        File.WriteAllText(CoveragePath(ws), JsonSerializer.Serialize(result));
    }

    public static Coverage? CoverageOf(Install.Workspace ws, string season)
    {
        try
        {
            return File.Exists(CoveragePath(ws))
                ? JsonSerializer.Deserialize<Dictionary<string, Coverage>>(File.ReadAllText(CoveragePath(ws)))?.GetValueOrDefault(season)
                : null;
        }
        catch (Exception e) when (e is JsonException or IOException) { return null; }
    }

    /// <summary>
    /// The dressed players of the NHL teams (STEA.LEAG 0, not the all-star teams from art 30 on): ROST.INDX → PLAY.ID__ →
    /// the player (SPBT/DPBT.INDX), ROST.TEAM → TEAM.ID__ → STEA.
    /// </summary>
    private static List<(long Audi, string Name, int Line)> DressedNhl(byte[] tdb)
    {
        var t = Data.Tdb.Read(tdb, "ROST", "PLAY", "TEAM", "STEA", "SPBT", "DPBT");
        IEnumerable<IReadOnlyDictionary<string, object>> Rows(string name) => t.TryGetValue(name, out var table) ? table.Records : [];
        static long N(IReadOnlyDictionary<string, object> r, string f) => r.TryGetValue(f, out var v) ? Convert.ToInt64(v) : -1;
        var people = new Dictionary<long, IReadOnlyDictionary<string, object>>();
        foreach (var r in Rows("SPBT").Concat(Rows("DPBT"))) people.TryAdd(N(r, "INDX"), r);
        var slot = Rows("PLAY").GroupBy(r => N(r, "INDX")).ToDictionary(g => g.Key, g => N(g.First(), "ID__"));
        var team = Rows("TEAM").GroupBy(r => N(r, "INDX")).ToDictionary(g => g.Key, g => N(g.First(), "ID__"));
        var stea = Rows("STEA").GroupBy(r => N(r, "INDX")).ToDictionary(g => g.Key, g => g.First());
        var list = new List<(long, string, int)>();
        foreach (var r in Rows("ROST"))
        {
            if (N(r, "DRES") == 0) continue;
            if (!slot.TryGetValue(N(r, "INDX"), out var p) || !people.TryGetValue(p, out var person)) continue;
            if (!team.TryGetValue(N(r, "TEAM"), out var tm) || !stea.TryGetValue(tm, out var st)) continue;
            if (N(st, "LEAG") != 0 || N(st, "ART_") >= 30) continue;
            var last = person.TryGetValue("LNME", out var l) ? (string)l : "";
            if (last.Contains("PlaceHolder")) continue;
            // the best line the player is on (L1C_, P1RW, G1__ ...: line, power play, goalie order), 9 for none
            int line = r.Where(f => f.Key.Length == 4 && f.Key[0] is 'L' or 'P' or 'G' && char.IsDigit(f.Key[1]) && Convert.ToInt64(f.Value) != 0)
                        .Select(f => f.Key[1] - '0').DefaultIfEmpty(9).Min();
            list.Add((N(person, "AUDI"), last, line));
        }
        return list;
    }

    /// <summary>
    /// Writes the extended bank: NHL 2004's with the NHL 06 names of <paramref name="wanted"/> that NHL 2004 lacks.
    /// <paramref name="readNhl06Big"/> hands NHL 06's .big as a stream to read once from the start. Returns how many names were added.
    /// </summary>
    public static int Run(Install.Workspace ws, byte[] idx06, Action<Action<Stream>> readNhl06Big, IEnumerable<long> wanted, IProgress<string>? log)
    {
        var dir = Dir(ws);
        if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true);
        var idx04 = File.ReadAllBytes(Path.Combine(ws.BaseDir, IdxPath));
        var have = Names(idx04);
        var source = Names(idx06);
        var ids = wanted.Select(w => (int)w).Where(w => w is > 0 and < 0x10000 && !have.ContainsKey(w) && source.ContainsKey(w))
                        .Distinct().Order().ToList();
        if (ids.Count == 0) return 0;

        // The category-0 takes of each wanted name: their byte ranges in NHL 06's .big.
        var takes = new List<(int Id, int Variant, long Offset, int Length)>();
        foreach (var id in ids)
        {
            var e = source[id];
            var detail = idx06.AsSpan(e.DetailOffset, e.DetailLength);
            int n = detail[5];
            int total = BinaryPrimitives.ReadInt32LittleEndian(detail[8..]);
            var starts = new List<int>();
            for (int i = 0; i < n; i++) starts.Add(detail[12 + 4 * i] << 8 | detail[13 + 4 * i]);
            for (int i = 0; i < n; i++)
            {
                if (detail[14 + 4 * i] != 0) continue;
                int end = starts.Where(s => s > starts[i]).DefaultIfEmpty(total).Min();
                takes.Add((id, detail[15 + 4 * i], e.BigOffset + (long)starts[i] * Block, (end - starts[i]) * Block));
            }
        }
        var data = new Dictionary<(long, int), byte[]>();
        readNhl06Big(s => data = ReadRanges(s, takes.Select(t => (t.Offset, t.Length)).ToList()));

        // The new .big: NHL 2004's, then the added takes (each a whole number of blocks).
        Directory.CreateDirectory(dir);
        var bigOut = Path.Combine(dir, "audpbpe.big");
        File.Copy(Path.Combine(ws.BaseDir, BigPath), bigOut);
        long bigLength = new FileInfo(bigOut).Length;
        var added = new List<(uint Key, byte[] Detail, uint BigOffset)>();
        var addedStreams = new Dictionary<int, List<byte[]>>();
        int spliced = 0;
        using (var big = new FileStream(bigOut, FileMode.Append, FileAccess.Write))
        {
            // One name: its takes (category 0, variants 0 and 1) one after the other, each a whole number of blocks.
            bool WriteName(int id, List<byte[]> streams)
            {
                var start = big.Position;
                var entries = new List<byte>();
                int blocks = 0;
                foreach (var stream in streams)
                {
                    int padded = (stream.Length + Block - 1) / Block * Block;
                    entries.AddRange([0, (byte)blocks, 0, (byte)(entries.Count / 4)]);
                    big.Write(stream);
                    big.Write(new byte[padded - stream.Length]);
                    blocks += padded / Block;
                }
                int count = entries.Count / 4;
                if (count == 0 || blocks > 255) { big.SetLength(start); big.Position = start; return false; }
                var detail = new byte[12 + entries.Count + 8];
                BinaryPrimitives.WriteUInt16LittleEndian(detail.AsSpan(2), (ushort)id);
                detail[4] = 2;
                detail[5] = (byte)count;
                BinaryPrimitives.WriteInt32LittleEndian(detail.AsSpan(8), blocks);
                entries.CopyTo(detail, 12);
                BinaryPrimitives.WriteInt32LittleEndian(detail.AsSpan(12 + entries.Count), 1);                     // category 0
                BinaryPrimitives.WriteInt32LittleEndian(detail.AsSpan(16 + entries.Count), count == 2 ? 3 : 1);   // variants
                uint type = id < 800 ? 1u : 3u;
                added.Add((type << 24 | (uint)id, detail, (uint)start));
                return true;
            }

            foreach (var group in takes.GroupBy(t => t.Id))
            {
                var streams = new List<byte[]>();
                foreach (var t in group.OrderBy(t => t.Variant).Take(2))
                {
                    if (!data.TryGetValue((t.Offset, t.Length), out var bytes)) continue;
                    var raw = StreamLength(bytes) is int len and > 0 ? bytes.AsSpan(0, len).ToArray() : bytes;
                    // NHL 06's MicroTalk has PCM blocks, NHL 2004's does not: repacked, not just relabelled
                    if (MicroTalk.ToNhl2004(raw, out _) is { } stream) streams.Add(stream);
                }
                if (WriteName(group.Key, streams)) addedStreams[group.Key] = streams;
            }

            // Names he never recorded, built from pieces of the bank's names (SplicedNames).
            var wantedSet = wanted.Select(w => (int)w).ToHashSet();
            using var big04 = File.OpenRead(Path.Combine(ws.BaseDir, BigPath));
            byte[]? Take(int number, int place)
            {
                if (addedStreams.TryGetValue(number, out var own)) return place < own.Count ? own[place] : null;
                if (!have.TryGetValue(number, out var e)) return null;
                return TakeOf(idx04, e, place, big04);
            }
            foreach (var recipe in SplicedNames.Recipes)
            {
                if (!wantedSet.Contains(recipe.Number) || have.ContainsKey(recipe.Number) || addedStreams.ContainsKey(recipe.Number)) continue;
                if (SplicedNames.Build(recipe, Take) is { } stream && WriteName(recipe.Number, [stream])) spliced++;
            }
        }

        var idxOut = Index(idx04, added);
        File.WriteAllBytes(Path.Combine(dir, "audpbpe.idx"), idxOut);

        var written = new Written(added.Count,
            new() { [BigPath] = Sha(bigOut), [IdxPath] = Convert.ToHexStringLower(SHA256.HashData(idxOut)) });
        File.WriteAllText(ListPath(ws), JsonSerializer.Serialize(written));
        log?.Report(UiText.T($"  Kommentar: {added.Count - spliced} Namen aus NHL 06 ergänzt, {spliced} aus Silben zusammengesetzt (+{(new FileInfo(bigOut).Length - bigLength) / 1048576} MB)",
                             $"  Commentary: {added.Count - spliced} names added from NHL 06, {spliced} built from syllables (+{(new FileInfo(bigOut).Length - bigLength) / 1048576} MB)"));
        return added.Count;
    }

    /// <summary>The <paramref name="place"/>-th category-0 take of a name in NHL 2004's bank, or null.</summary>
    private static byte[]? TakeOf(byte[] idx, Entry e, int place, Stream big)
    {
        var detail = idx.AsSpan(e.DetailOffset, e.DetailLength);
        int n = detail[5];
        int total = BinaryPrimitives.ReadInt32LittleEndian(detail[8..]);
        var starts = new List<int>();
        for (int i = 0; i < n; i++) starts.Add(detail[12 + 4 * i] << 8 | detail[13 + 4 * i]);
        int seen = 0;
        for (int i = 0; i < n; i++)
        {
            if (detail[14 + 4 * i] != 0 || seen++ != place) continue;
            int end = starts.Where(s => s > starts[i]).DefaultIfEmpty(total).Min();
            var buf = new byte[(end - starts[i]) * Block];
            big.Position = e.BigOffset + (long)starts[i] * Block;
            big.ReadExactly(buf);
            return StreamLength(buf) is int len and > 0 ? buf[..len] : buf;
        }
        return null;
    }

    /// <summary>NHL 2004's index with <paramref name="added"/> records: all sorted, the details after the table, NHL 2004's first.</summary>
    private static byte[] Index(byte[] idx04, List<(uint Key, byte[] Detail, uint BigOffset)> added)
    {
        var old = Records(idx04);
        int detailsStart = 4 * HeaderInts + Record * old.Count;
        var oldDetails = idx04.AsSpan(detailsStart).ToArray();
        int shift = Record * added.Count;
        var all = old.Select(o => (o.Key, o.DetailLength, DetailOffset: o.DetailOffset + shift, o.BigOffset)).ToList();
        int next = detailsStart + shift + oldDetails.Length;
        var newDetails = new MemoryStream();
        foreach (var a in added)
        {
            all.Add((a.Key, a.Detail.Length, next + (int)newDetails.Length, a.BigOffset));
            newDetails.Write(a.Detail);
        }
        all = [.. all.OrderBy(r => r.Key)];   // stable: NHL 2004's duplicate keeps its order
        var idxOut = new byte[next + newDetails.Length];
        var header = idx04.AsSpan(0, 4 * HeaderInts).ToArray();
        foreach (var a in added)
        {
            int t = (int)(a.Key >> 24);
            BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(4 * t), BinaryPrimitives.ReadInt32LittleEndian(header.AsSpan(4 * t)) + 1);
        }
        BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(4 * (HeaderInts - 1)), all.Count);
        header.CopyTo(idxOut, 0);
        for (int i = 0; i < all.Count; i++)
        {
            var r = idxOut.AsSpan(4 * HeaderInts + Record * i);
            BinaryPrimitives.WriteUInt32LittleEndian(r, all[i].Key);
            BinaryPrimitives.WriteInt32LittleEndian(r[4..], all[i].DetailLength);
            BinaryPrimitives.WriteInt32LittleEndian(r[8..], all[i].DetailOffset);
            BinaryPrimitives.WriteUInt32LittleEndian(r[12..], all[i].BigOffset);
        }
        oldDetails.CopyTo(idxOut, detailsStart + shift);
        newDetails.ToArray().CopyTo(idxOut, next);
        return idxOut;
    }

    private static string Sha(string file)
    {
        using var s = File.OpenRead(file);
        return Convert.ToHexStringLower(SHA256.HashData(s));
    }

    /// <summary>The wanted byte ranges of a stream that can only be read forward.</summary>
    private static Dictionary<(long, int), byte[]> ReadRanges(Stream s, List<(long Offset, int Length)> ranges)
    {
        var result = new Dictionary<(long, int), byte[]>();
        long pos = 0;
        var skip = new byte[1 << 16];
        foreach (var r in ranges.Distinct().OrderBy(r => r.Offset))
        {
            if (r.Offset < pos) continue;   // overlapping: not in a name bank
            while (pos < r.Offset)
            {
                int n = s.Read(skip, 0, (int)Math.Min(skip.Length, r.Offset - pos));
                if (n <= 0) return result;
                pos += n;
            }
            var buf = new byte[r.Length];
            s.ReadExactly(buf);
            pos += r.Length;
            result[r] = buf;
        }
        return result;
    }

    /// <summary>Length of the SCHl stream at the start (through its SCEl block), or -1.</summary>
    internal static int StreamLength(byte[] b)
    {
        int p = 0;
        while (p + 8 <= b.Length)
        {
            var tag = System.Text.Encoding.ASCII.GetString(b, p, 4);
            int size = BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(p + 4));
            if (size < 8 || p + size > b.Length) return -1;
            p += size;
            if (tag == "SCEl") return p;
        }
        return -1;
    }

}
