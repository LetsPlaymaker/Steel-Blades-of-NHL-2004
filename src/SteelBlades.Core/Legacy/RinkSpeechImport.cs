using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text.Json;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// The German PA announcer of NHL 06 / NHL 07 in NHL 2004 (launcher: "Hallensprecher: Deutsch").
///
/// NHL 2004's announcer bank is rinkspch\audrinke.big with required\audmisc\audrinke.idx, laid out like the
/// play-by-play bank (<see cref="CommentaryImport"/>): records by key (type &lt;&lt; 24 | number) and details
/// (u16 category, u16 id, u8 attribute bytes per take, u8 takes, u16 0, u32 length in blocks, per take a
/// big-endian u16 start block and the attribute bytes, then the attribute masks). NHL 06/07 have the same
/// bank in English (audrinke) and German (audrinkg); within a game both languages use the same numbers for
/// the same lines (lengths correlate, r 0.72 in NHL 07), only the category codes differ.
///
/// What is mapped (docs\10-nachfolger-import.md, "Hallensprecher"):
/// - lines (type 1, category E003): NHL 06's English bank is NHL 2004's recordings renumbered; matched by
///   sound (<see cref="Lines"/>, 222 of 233), the German line is the one with NHL 06/07's number;
/// - numbers 0-99 (type 4, E004): the same numbers;
/// - player names (2004: type 2, category E005, the id is the person number SPBT.AUDI; 06/07: type 7): the
///   German names replace the English ones: 3334 people in NHL 07 (Crosby, Ovechkin …), 2511 in NHL 06.
///   Players the German announcer does not know get no name (as new players had none before), so no line
///   switches voices;
/// - 25 special names (2004 type 2, E032; 06/07 type 5): by person number.
/// Kept as in NHL 2004: the rest of type 2 (sounds, no language) and types 3 and 6, which the German bank has
/// in another order (by ear, not yet).
/// The German streams (MicroTalk with PCM blocks) are repacked for NHL 2004 like the commentary names.
/// d3d8.dll opens the new bank in place of the English one when the ini says [hd] speech-de=1.
/// </summary>
public static class RinkSpeechImport
{
    public const string Group = "speech-de", GroupEn07 = "speech-en07";
    public const string BigPath = @"rinkspch\audrinke.big";
    public const string IdxPath = @"required\audmisc\audrinke.idx";
    public const string Nhl06Big = "audio/speech/audrinkg.big", Nhl06Idx = "audio/speech/audrinkg.idx";
    public const string Nhl07EnBig = "audio/speech/audrinke.big", Nhl07EnIdx = "audio/speech/audrinke.idx";
    private const int Version = 1, HeaderInts = 22, Record = 16, Block = 256;
    private const int CatLine = 0xE003, CatNumber = 0xE004, CatName = 0xE005, CatSpecial = 0xE032;

    /// <summary>NHL 2004's line number → NHL 06/07's (the same recording, matched by sound).</summary>
    private static readonly Dictionary<int, int> Lines = new()
    {
        [0] = 0, [1] = 1, [2] = 2, [3] = 3, [4] = 4, [5] = 5, [6] = 6, [7] = 7, [8] = 8, [9] = 9, [10] = 10, [11] = 11,
        [12] = 12, [13] = 13, [14] = 14, [15] = 15, [16] = 16, [17] = 17, [18] = 18, [19] = 19, [20] = 20, [21] = 21,
        [22] = 22, [23] = 23, [24] = 24, [25] = 25, [26] = 26, [27] = 27, [28] = 28, [29] = 29, [30] = 30, [31] = 31,
        [32] = 32, [33] = 33, [34] = 34, [35] = 35, [36] = 36, [37] = 37, [38] = 38, [39] = 39, [40] = 40, [41] = 41,
        [42] = 42, [43] = 43, [44] = 44, [45] = 45, [46] = 46, [47] = 47, [48] = 48, [49] = 49, [50] = 50, [51] = 51,
        [52] = 52, [53] = 53, [56] = 56, [57] = 57, [58] = 58, [59] = 59, [60] = 60, [61] = 61, [62] = 62, [63] = 63,
        [64] = 64, [65] = 65, [66] = 66, [67] = 67, [68] = 68, [69] = 69, [70] = 70, [71] = 71, [72] = 72, [73] = 73,
        [74] = 74, [76] = 76, [77] = 77, [78] = 78, [79] = 79, [80] = 80, [81] = 81, [82] = 82, [83] = 83, [84] = 84,
        [85] = 85, [86] = 86, [87] = 87, [88] = 88, [89] = 89, [90] = 90, [91] = 91, [92] = 92, [93] = 93, [100] = 256,
        [102] = 257, [103] = 258, [104] = 259, [106] = 260, [108] = 261, [109] = 262, [110] = 263, [111] = 264,
        [112] = 265, [113] = 266, [115] = 267, [116] = 268, [117] = 269, [118] = 270, [119] = 271, [121] = 272,
        [122] = 273, [123] = 274, [124] = 275, [125] = 276, [126] = 277, [127] = 278, [128] = 279, [129] = 280,
        [130] = 281, [131] = 282, [132] = 283, [133] = 284, [134] = 285, [135] = 286, [136] = 287, [137] = 288,
        [138] = 289, [139] = 290, [145] = 291, [149] = 292, [151] = 293, [152] = 294, [153] = 295, [154] = 296,
        [155] = 297, [156] = 298, [157] = 299, [158] = 300, [159] = 301, [160] = 302, [161] = 303, [162] = 304,
        [163] = 305, [164] = 306, [165] = 307, [166] = 308, [167] = 309, [168] = 310, [169] = 311, [170] = 312,
        [171] = 313, [172] = 314, [173] = 315, [174] = 316, [175] = 317, [176] = 318, [177] = 319, [178] = 320,
        [179] = 321, [180] = 322, [181] = 323, [190] = 324, [191] = 325, [192] = 326, [193] = 327, [194] = 328,
        [195] = 329, [196] = 330, [197] = 331, [200] = 332, [201] = 333, [202] = 334, [203] = 335, [204] = 336,
        [205] = 337, [206] = 338, [207] = 339, [208] = 340, [209] = 341, [210] = 342, [211] = 343, [212] = 344,
        [213] = 345, [214] = 346, [215] = 347, [216] = 348, [217] = 349, [218] = 350, [219] = 351, [220] = 352,
        [221] = 353, [222] = 354, [223] = 355, [224] = 356, [225] = 357, [226] = 358, [227] = 359, [228] = 360,
        [229] = 361, [230] = 362, [231] = 363, [232] = 364, [233] = 365, [234] = 366, [235] = 367, [237] = 368,
        [238] = 369, [239] = 370, [240] = 371, [241] = 372, [242] = 373, [243] = 374, [244] = 375, [245] = 376,
        [246] = 377, [247] = 378, [248] = 379, [249] = 380, [250] = 381, [251] = 382, [252] = 383, [253] = 384,
        [254] = 385, [255] = 386,
    };

    private static string Dir(Install.Workspace ws, string group = Group) => Path.Combine(LegacyImport.Dir(ws), group);

    /// <summary>Whether the import built a bank (speech-de: German, speech-en07: English with NHL 07's names).</summary>
    public static bool Imported(Install.Workspace ws, string group = Group) => File.Exists(Path.Combine(Dir(ws, group), "speech.json"));

    private sealed record Rec(uint Key, byte[] Detail, uint BigOffset);

    private static List<Rec> Records(byte[] idx)
    {
        int count = BinaryPrimitives.ReadInt32LittleEndian(idx.AsSpan(4 * (HeaderInts - 1)));
        var list = new List<Rec>(count);
        for (int i = 0; i < count; i++)
        {
            var r = idx.AsSpan(4 * HeaderInts + Record * i);
            int len = BinaryPrimitives.ReadInt32LittleEndian(r[4..]), off = BinaryPrimitives.ReadInt32LittleEndian(r[8..]);
            list.Add(new(BinaryPrimitives.ReadUInt32LittleEndian(r), idx.AsSpan(off, len).ToArray(), BinaryPrimitives.ReadUInt32LittleEndian(r[12..])));
        }
        return list;
    }

    /// <summary>
    /// A German name's take attributes as NHL 2004 knows them: its own names use the values 0, 1 and 3, each once.
    /// Other values (a single take labelled 1, twice 1 in one record …) become 0 … n-1; the mask after the takes
    /// (padded to 4 bytes with 0x70) follows.
    /// </summary>
    private static byte[] NameAttributes(byte[] d)
    {
        int a = d[4], n = d[5];
        if (a != 1 || n == 0) return d;
        var values = Enumerable.Range(0, n).Select(i => d[14 + 3 * i]).ToList();
        if (values.Distinct().Count() == n && values.All(v => v is 0 or 1 or 3)) return d;
        uint mask = 0;
        for (int i = 0; i < n; i++) { d[14 + 3 * i] = (byte)i; mask |= 1u << i; }
        int at = (12 + 3 * n + 3) / 4 * 4;
        if (at + 4 <= d.Length) BinaryPrimitives.WriteUInt32LittleEndian(d.AsSpan(at), mask);
        return d;
    }

    private static int Category(byte[] d) => BinaryPrimitives.ReadUInt16LittleEndian(d);
    private static int Id(byte[] d) => BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(2));

    /// <summary>The takes of a record: their bytes (each one SCHl stream).</summary>
    private static List<byte[]> Takes(Rec r, byte[] big)
    {
        var d = r.Detail;
        int a = d[4], n = d[5], total = BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(8)), w = 2 + a;
        var starts = Enumerable.Range(0, n).Select(i => d[12 + w * i] << 8 | d[13 + w * i]).ToList();
        var list = new List<byte[]>();
        foreach (var s in starts)
        {
            int end = starts.Where(x => x > s).DefaultIfEmpty(total).Min();
            long from = r.BigOffset + (long)s * Block;
            int len = (int)Math.Min((end - s) * Block, big.Length - from);
            if (len <= 0) { list.Add([]); continue; }
            var bytes = big.AsSpan((int)from, len).ToArray();
            list.Add(CommentaryImport.StreamLength(bytes) is int l and > 0 ? bytes[..l] : bytes);
        }
        return list;
    }

    /// <summary>
    /// Builds the German bank from NHL 07's (preferred) or NHL 06's audrinkg.big/.idx. <paramref name="idx05"/>/<paramref name="big05"/>:
    /// NHL 2005's (the same voice: 2394 of 2399 shared names equally long), for the names NHL 06/07 no longer
    /// have (21 players of 2003-2005).
    /// </summary>
    public static int Run(Install.Workspace ws, byte[]? idxDe, byte[]? bigDe, IProgress<string>? log, byte[]? idx05 = null, byte[]? big05 = null) =>
        Build(ws, Group, idxDe, bigDe, english: false, log, idx05 is not null && big05 is not null ? (idx05, big05) : null);

    /// <summary>
    /// Builds the English bank with NHL 07's names (audrinke.big/.idx of NHL 07). NHL 07's English announcer is
    /// NHL 2004's: the same recordings under the same numbers (lines and names correlate 0.97-0.99 at equal
    /// length), with 4759 names instead of 2940 (+2149: Crosby, Ovechkin …). NHL 2004's own records stay; the
    /// names are NHL 07's where it has the person, NHL 2004's otherwise (330 only NHL 2004 has).
    /// </summary>
    public static int RunEnglish07(Install.Workspace ws, byte[]? idx07, byte[]? big07, IProgress<string>? log) =>
        Build(ws, GroupEn07, idx07, big07, english: true, log);

    private static int Build(Install.Workspace ws, string group, byte[]? idxDe, byte[]? bigDe, bool english, IProgress<string>? log,
                             (byte[] Idx, byte[] Big)? extraNames = null)
    {
        var dir = Dir(ws, group);
        if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true);
        if (idxDe is null || bigDe is null) return 0;
        log?.Report(english
            ? UiText.T("Englischer Hallensprecher (NHL 06/07) wird gebaut …", "Building the English arena announcer (NHL 06/07) …")
            : UiText.T("Deutscher Hallensprecher aus NHL 2005/06/07 wird übernommen …", "Taking the German PA announcer from NHL 2005/06/07 …"));
        var idx04 = File.ReadAllBytes(Path.Combine(ws.BaseDir, IdxPath));
        var old = Records(idx04);
        var de = Records(idxDe).GroupBy(r => r.Key).ToDictionary(g => g.Key, g => g.First());
        Rec? German(int type, int number) => de.GetValueOrDefault((uint)type << 24 | (uint)number);

        Directory.CreateDirectory(dir);
        var bigOut = Path.Combine(dir, "audrinke.big");
        var records = new List<Rec>();
        int lines = 0, numbers = 0, names = 0, special = 0;
        using (var big04 = File.OpenRead(Path.Combine(ws.BaseDir, BigPath)))
        using (var output = new FileStream(bigOut, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20))
        {
            var bytes04 = new byte[big04.Length];
            big04.ReadExactly(bytes04);

            // a record with its takes written to the new .big; the detail's own takes list rewritten
            Rec Write(uint key, byte[] detail, List<byte[]> streams)
            {
                long start = output.Position;
                var d = (byte[])detail.Clone();
                int a = d[4], w = 2 + a, blocks = 0;
                for (int i = 0; i < streams.Count; i++)
                {
                    BinaryPrimitives.WriteUInt16BigEndian(d.AsSpan(12 + w * i), (ushort)blocks);
                    output.Write(streams[i]);
                    int padded = (streams[i].Length + Block - 1) / Block * Block;
                    output.Write(new byte[padded - streams[i].Length]);
                    blocks += padded / Block;
                }
                BinaryPrimitives.WriteInt32LittleEndian(d.AsSpan(8), blocks);
                return new Rec(key, d, (uint)start);
            }
            // NHL 2004's own record, unchanged
            Rec Keep(Rec r) => Write(r.Key, r.Detail, Takes(r, bytes04));
            // a German record under NHL 2004's key, category and id (null if a take cannot be read). With a template
            // (the English record it replaces) the record keeps NHL 2004's detail as it is: its takes, their
            // attributes and masks; the German takes fill its slots in order (repeated if German has fewer). The
            // German banks label their takes with values NHL 2004 does not know (lines 5 and 6, numbers 3, special
            // names an attribute byte where NHL 2004 has none); with those the game's speech stopped altogether,
            // play-by-play included (player test 30.12.2026).
            Rec? FromGerman(uint key, int category, int id, Rec g, Rec? template, byte[]? big = null)
            {
                var streams = new List<byte[]>();
                foreach (var t in Takes(g, big ?? bigDe))
                {
                    if (t.Length == 0) return null;
                    var s = MicroTalk.Decode(t) is not null ? t : MicroTalk.ToNhl2004(t, out _);
                    if (s is null) return null;
                    streams.Add(s);
                }
                if (streams.Count == 0) return null;
                if (template is not null)
                {
                    int slots = template.Detail[5];
                    return Write(key, template.Detail, [.. Enumerable.Range(0, slots).Select(i => streams[i % streams.Count])]);
                }
                var d = NameAttributes((byte[])g.Detail.Clone());
                BinaryPrimitives.WriteUInt16LittleEndian(d, (ushort)category);
                BinaryPrimitives.WriteUInt16LittleEndian(d.AsSpan(2), (ushort)id);
                return Write(key, d, streams);
            }

            foreach (var r in old)
            {
                int type = (int)(r.Key >> 24), cat = Category(r.Detail), id = Id(r.Detail);
                if (cat == CatName) continue;   // the names come below
                if (english) { records.Add(Keep(r)); continue; }
                Rec? made = null;
                if (cat == CatLine && Lines.TryGetValue(id, out var line) && German(1, line) is { } gl) { made = FromGerman(r.Key, cat, id, gl, r); if (made is not null) lines++; }
                else if (cat == CatNumber && German(4, id) is { } gn) { made = FromGerman(r.Key, cat, id, gn, r); if (made is not null) numbers++; }
                else if (cat == CatSpecial && German(5, id) is { } gs) { made = FromGerman(r.Key, cat, id, gs, r); if (made is not null) special++; }
                records.Add(made ?? Keep(r));
            }
            // names: type 2 after its other entries, numbered in person order as in NHL 2004
            uint nextName = (uint)old.Where(r => r.Key >> 24 == 2 && Category(r.Detail) != CatName).Select(r => (int)(r.Key & 0xFFFFFF) + 1).DefaultIfEmpty(0).Max();
            var newNames = de.Values.Where(r => r.Key >> 24 == 7).GroupBy(r => Id(r.Detail)).ToDictionary(g => g.Key, g => g.First());
            // names only the older game (NHL 2005) has, from its own .big
            var extra = extraNames is { } x
                ? Records(x.Idx).Where(r => r.Key >> 24 == 7 && !newNames.ContainsKey(Id(r.Detail))).GroupBy(r => Id(r.Detail)).ToDictionary(g => g.Key, g => g.First())
                : new Dictionary<int, Rec>();
            foreach (var person in extra.Keys) newNames[person] = extra[person];
            // English: NHL 2004's names of people NHL 07 does not have stay (the same voice)
            var ownNames = english
                ? old.Where(r => Category(r.Detail) == CatName && !newNames.ContainsKey(Id(r.Detail))).GroupBy(r => Id(r.Detail)).ToDictionary(g => g.Key, g => g.First())
                : new Dictionary<int, Rec>();
            foreach (var person in newNames.Keys.Concat(ownNames.Keys).Order())
            {
                uint key = 2u << 24 | nextName;
                Rec? made = newNames.TryGetValue(person, out var g) ? FromGerman(key, CatName, person, g, null, extra.ContainsKey(person) ? extraNames!.Value.Big : null)
                    : Write(key, ownNames[person].Detail, Takes(ownNames[person], bytes04));
                if (made is null) continue;
                records.Add(made); nextName++;
                if (g is not null) names++;
            }
        }

        // the index: NHL 2004's header with the new counts, records sorted by key, details after them
        records = [.. records.OrderBy(r => r.Key)];
        var header = idx04.AsSpan(0, 4 * HeaderInts).ToArray();
        for (int t = 1; t < HeaderInts - 1; t++)
            BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(4 * t), records.Count(r => r.Key >> 24 == t));
        BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(4 * (HeaderInts - 1)), records.Count);
        using var idx = new MemoryStream();
        idx.Write(header);
        int detailAt = 4 * HeaderInts + Record * records.Count;
        var rec = new byte[Record];
        foreach (var r in records)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(rec, r.Key);
            BinaryPrimitives.WriteInt32LittleEndian(rec.AsSpan(4), r.Detail.Length);
            BinaryPrimitives.WriteInt32LittleEndian(rec.AsSpan(8), detailAt);
            BinaryPrimitives.WriteUInt32LittleEndian(rec.AsSpan(12), r.BigOffset);
            idx.Write(rec);
            detailAt += r.Detail.Length;
        }
        foreach (var r in records) idx.Write(r.Detail);
        File.WriteAllBytes(Path.Combine(dir, "audrinke.idx"), idx.ToArray());
        File.WriteAllText(Path.Combine(dir, "speech.json"), JsonSerializer.Serialize(new { Version, lines, numbers, names, special }));
        log?.Report(english
            ? UiText.T($"  {names} Namen aus NHL 07", $"  {names} names from NHL 07")
            : UiText.T($"  {lines} Ansagen, {numbers} Zahlen, {names} Namen auf Deutsch", $"  {lines} lines, {numbers} numbers, {names} names in German"));
        return names;
    }

    /// <summary>The banks' two files under steelblades\hd\speech-de and \speech-en07 (opened by d3d8.dll when chosen).</summary>
    public static IEnumerable<Install.OverlayFile> Overlay(Install.Workspace ws)
    {
        foreach (var group in new[] { Group, GroupEn07 })
        {
            if (!Imported(ws, group)) continue;
            foreach (var (file, path) in new[] { ("audrinke.big", BigPath), ("audrinke.idx", IdxPath) })
            {
                var source = Path.Combine(Dir(ws, group), file);
                using var s = File.OpenRead(source);
                yield return Install.OverlayFile.FromFile($@"steelblades\hd\{group}\{path}", source, Convert.ToHexStringLower(SHA256.HashData(s)), $"legacy:{group}");
            }
        }
    }
}
