using System.Buffers.Binary;
using System.IO.Compression;
using SteelBlades.Core.Archives;
using SteelBlades.Core.Data;
using SteelBlades.Core.Imaging;
using SteelBlades.Core.Iso;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// Extra jerseys from NHL 06 and NHL 07 (disc images in DISCS), converted into NHL 2004's format.
///
/// NHL 2004 keeps each uniform as gamedata\jerseys.viv|uniTTTV.viv (TTT = the team's ART_ number in
/// STEA, V = variant) with three texture banks: uniTTTV.fsh (torso, helmets, numbers, arms), glovTTTV.fsh,
/// letrsTTTV.fsh (name letters). NHL 06 has the same texture layout in uniTTT_V.fsh, numTTT_V.fsh and
/// letters_TTT_V.fsh. Each NHL 2004 texture keeps its header, size, format and mip count; only the
/// pixels come from NHL 06 (gloves and goalie gear stay those of the most similar NHL 2004 jersey).
/// How many jerseys a team has is STEA.JRSY in db\db.viv (nhl2004PC.tdb, 4 bits). The game names a jersey's
/// files by art * 10 + variant, which allows ten; d3d8.dll (jerseyslots.cpp) gives variants 10-14 numbers of
/// their own (<see cref="FileNumber"/>), so a team gets up to 15. The menu names them "Vintage 8-13"
/// (LegacyImport.UniformNames). The selection menu shows
/// fe\nhl\images2\torfs\torfTTTV.jpg, drawn here from the torso texture (see <see cref="TorfMap"/>).
/// </summary>
public static class JerseyImport
{
    public const string JerseysViv = @"gamedata\jerseys.viv";
    public const string DbViv = @"db\db.viv";
    public const string Torfs = @"fe\nhl\images2\torfs";

    private const int MaxJerseys = 15;

    /// <summary>
    /// The number in a jersey's file names (uniNNNN.viv, torfNNNN.jpg): art * 10 + variant as in the game, from
    /// variant 10 on 1000 + art * 5 + (variant - 10) (d3d8.dll jerseyslots.cpp computes the same).
    /// </summary>
    public static int FileNumber(int art, int variant) => variant < 10 || art >= 100 ? art * 10 + variant : 1000 + art * 5 + variant - 10;

    /// <summary>A successor disc and the variants (by team, STEA.ABBR) to take from it.</summary>
    /// <param name="DbIsoPath">The disc with db\db.viv when it is another one (NHL 2005: jerseys on disc 1, the database on disc 2).</param>
    public sealed record Source(string IsoPath, string Game, string TdbName, IReadOnlyDictionary<string, int[]> Picks, string? DbIsoPath = null);

    /// <summary>
    /// NHL 06 variants that NHL 2004 does not have, per team (by STEA.ABBR), picked by comparing all
    /// torso textures side by side (docs\10-nachfolger-import.md). NHL 06 redrew the old jerseys too,
    /// so they are not taken again.
    /// </summary>
    public static readonly Dictionary<string, int[]> Picks06 = new(StringComparer.Ordinal)
    {
        ["ANA"] = [2], ["ATL"] = [2], ["BOS"] = [6], ["CGY"] = [1, 6, 7], ["CHI"] = [5], ["CBJ"] = [2],
        ["DAL"] = [4, 5, 6, 9, 10, 7, 8, 11, 12], ["EDM"] = [5], ["LA"] = [6, 7, 8], ["MIN"] = [2], ["MTL"] = [4, 5, 6],
        ["NJ"] = [4, 5, 6, 7], ["NYI"] = [5], ["NYR"] = [5, 6], ["PHI"] = [5], ["PHX"] = [7, 8], ["PIT"] = [6, 7],
        ["STL"] = [5, 6], ["TOR"] = [6, 7, 8], ["VAN"] = [10, 11],
        // New designs of national teams, all-star teams and European clubs: both NHL 06 jerseys.
        ["CAN"] = [0, 1], ["USA"] = [0, 1], ["BEL"] = [0, 1], ["EAS"] = [0, 1], ["WES"] = [0, 1],
        ["CZE"] = [0, 1], ["GBR"] = [0, 1], ["FIN"] = [0, 1], ["FRA"] = [0, 1], ["GER"] = [0, 1], ["ITA"] = [0, 1],
        ["JPN"] = [0, 1], ["KAZ"] = [0, 1], ["LAT"] = [0, 1], ["NOR"] = [0, 1], ["POL"] = [0, 1], ["RUS"] = [0, 1],
        ["SLV"] = [0, 1], ["SWE"] = [0, 1], ["SWI"] = [0, 1], ["UKR"] = [0, 1],
        ["MAN"] = [0, 1], ["AUG"] = [0, 1], ["DEG"] = [0, 1], ["EBB"] = [0, 1], ["ING"] = [0, 1], ["FRL"] = [0, 1],
        ["HHF"] = [0, 1], ["HAN"] = [0, 1], ["IEC"] = [0, 1], ["KAS"] = [0, 1], ["KEC"] = [0, 1], ["KEV"] = [0, 1],
        ["NIT"] = [0, 1], ["DIF"] = [0, 1], ["FBK"] = [0, 1], ["LHC"] = [0, 1], ["LHF"] = [0, 1], ["VF"] = [0, 1],
        ["ÄSS"] = [0, 1],
    };

    /// <summary>
    /// NHL 07 variants that are new designs: at least 18 (mean difference of 48×48 torso thumbnails) away
    /// from every NHL 2004 and every NHL 06 jersey of the team (tools\scripts\jersey07_new.py; redraws of the
    /// same design stay below 17). The NHL clubs' 07 jerseys are NHL 06's, pixel for pixel, except Anaheim's
    /// new "Ducks" set; European clubs have their 2006/07 designs.
    /// </summary>
    public static readonly Dictionary<string, int[]> Picks07 = new(StringComparer.Ordinal)
    {
        ["ANA"] = [0, 1], ["AUG"] = [0, 1], ["BLU"] = [0, 1], ["DEG"] = [0, 1], ["DIF"] = [0, 1], ["EBB"] = [0, 1],
        ["FRL"] = [0, 1], ["HAN"] = [0, 1], ["HHF"] = [0, 1], ["HV"] = [0, 1], ["IEC"] = [1], ["ING"] = [0, 1],
        ["KAS"] = [0, 1], ["KEC"] = [0, 1], ["KEV"] = [0, 1], ["LIF"] = [0, 1], ["MAN"] = [0, 1, 2], ["MOD"] = [0, 1],
        ["NIT"] = [0, 1], ["SSK"] = [0, 1], ["TIK"] = [0, 1],
    };

    /// <summary>
    /// NHL 2005 variants (disc 1) that are new designs: different from every NHL 2004 and NHL 06 jersey of the
    /// team, picked by eye from the side-by-side sheets (30.12.2026; redraws of NHL 2004's design and NHL 06's
    /// own picks are not taken again). Mostly the 2004/05 designs of national teams and DEL clubs; Anaheim's
    /// "Wild Wing" alternate.
    /// </summary>
    public static readonly Dictionary<string, int[]> Picks05 = new(StringComparer.Ordinal)
    {
        ["ANA"] = [5], ["CAN"] = [0, 1, 2, 3], ["USA"] = [0, 1, 2], ["GER"] = [0, 1], ["JPN"] = [0, 1], ["SWI"] = [0, 1],
        ["AUG"] = [0, 1], ["EBB"] = [0, 1], ["FRL"] = [0, 1], ["IEC"] = [0, 1], ["ING"] = [0, 1], ["KEC"] = [0, 1],
        ["KEV"] = [0, 1], ["MAN"] = [0, 1], ["NIT"] = [0, 1],
    };

    /// <summary>
    /// Without NHL 06: the same jerseys as <see cref="Picks06"/>, as NHL 07 has them (identical pictures,
    /// other numbers in places). Taken before <see cref="Picks07"/>. European clubs redrew theirs for 07.
    /// </summary>
    public static readonly Dictionary<string, int[]> Picks06From07 = new(StringComparer.Ordinal)
    {
        ["ANA"] = [2], ["ATL"] = [1], ["BOS"] = [6], ["CBJ"] = [2], ["CGY"] = [1, 6, 7], ["CHI"] = [5],
        ["DAL"] = [4, 5, 6, 9, 10], ["EDM"] = [5], ["LA"] = [6, 7, 8], ["MIN"] = [2], ["MTL"] = [4, 5, 6],
        ["NJ"] = [4, 5, 6, 7], ["NYI"] = [5], ["NYR"] = [5, 6], ["PHI"] = [5], ["PHX"] = [7, 8], ["PIT"] = [6, 7],
        ["STL"] = [5, 6], ["TOR"] = [6, 7, 8],
        ["CAN"] = [0, 1], ["USA"] = [0, 1], ["BEL"] = [0, 1], ["EAS"] = [0, 1], ["WES"] = [0, 1], ["CZE"] = [0, 1],
        ["GBR"] = [0, 1], ["FIN"] = [0, 1], ["FRA"] = [0, 1], ["GER"] = [0, 1], ["ITA"] = [0, 1], ["JPN"] = [0, 1],
        ["KAZ"] = [0, 1], ["LAT"] = [0, 1], ["NOR"] = [0, 1], ["POL"] = [0, 1], ["RUS"] = [0, 1], ["SLV"] = [0, 1],
        ["SWE"] = [0, 1], ["SWI"] = [0, 1], ["UKR"] = [0, 1], ["IEC"] = [0], ["LHF"] = [0, 1], ["VF"] = [0, 1],
        ["ÄSS"] = [0, 1],
    };

    /// <summary>NHL 2004 texture name → NHL 06 name (HELM is the Bauer helmet, HEL4 in NHL 06).</summary>
    private static readonly Dictionary<string, string> Rename = new(StringComparer.Ordinal) { ["HELM"] = "HEL4" };

    private sealed record Team(int Record, string Abbr, int Art, int Jerseys);

    /// <summary>
    /// Writes jerseys.viv and the new previews into <paramref name="output"/> (game-relative), the new
    /// jersey count of each team into <paramref name="newCounts"/> (for db.viv, see <see cref="SetJerseyCounts"/>;
    /// <paramref name="dbViv"/> is NHL 2004's) and the game each new preview comes from into
    /// <paramref name="origins"/> (torfTTTV → "NHL 07"). Returns the number of jerseys added.
    /// </summary>
    public static int Run(Install.Workspace ws, IReadOnlyList<Source> sources, byte[] dbViv, string output,
                          Dictionary<string, int> newCounts, Dictionary<string, string> origins, IProgress<string>? log)
    {
        var teams04 = TeamsOf(dbViv, "nhl2004PC.tdb");
        using var base04 = VivArchive.Open(Path.Combine(ws.BaseDir, JerseysViv));
        var byName04 = base04.Entries.ToDictionary(e => e.Name, StringComparer.OrdinalIgnoreCase);
        var torf = new TorfMap(ws);
        var count = teams04.ToDictionary(t => t.Abbr, t => t.Jerseys, StringComparer.Ordinal);
        var thumbs04 = new Dictionary<string, List<(byte[] Viv, Bgra32 Thumb)>>(StringComparer.Ordinal);
        foreach (var team in teams04)
        {
            var list = new List<(byte[], Bgra32)>();
            for (int v = 0; v < team.Jerseys; v++)
                if (byName04.TryGetValue($"uni{team.Art:D3}{v}.viv", out var e))
                {
                    var bytes = base04.Read(e);
                    list.Add((bytes, Thumb(TorsOf(UniBank(bytes)))));
                }
            thumbs04[team.Abbr] = list;
        }

        var added = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var source in sources)
        {
            var (viv, artSrc) = ReadSource(source);
            var entries = VivArchive.Parse(viv).ToDictionary(e => e.Name, StringComparer.OrdinalIgnoreCase);
            byte[] Bank(string name) =>
                entries.TryGetValue(name, out var e) ? RefPack.Unwrap(viv.AsSpan((int)e.Offset, (int)e.Size).ToArray())
                    : throw new InvalidDataException($"{source.Game} jerseys.viv: {name} missing.");
            foreach (var team in teams04)
            {
                if (!source.Picks.TryGetValue(team.Abbr, out var picks) || !artSrc.TryGetValue(team.Abbr, out var aSrc)
                    || team.Jerseys == 0 || thumbs04[team.Abbr].Count == 0) continue;
                int before = count[team.Abbr];
                foreach (var v in picks)
                {
                    if (count[team.Abbr] >= MaxJerseys) break;
                    var tag = $"{aSrc:D3}_{v}";
                    if (!entries.ContainsKey($"uni{tag}.fsh")) continue;
                    byte[][] banks = [Bank($"uni{tag}.fsh"), Bank($"num{tag}.fsh"), Bank($"letters_{tag}.fsh")];
                    var thumb = Thumb(Fsh.Decode(banks[0], Fsh.Entries(banks[0]).First(e => e.Name == "TORS")));
                    var template = thumbs04[team.Abbr].MinBy(t => Distance(t.Thumb, thumb)).Viv;
                    var id = $"{FileNumber(team.Art, count[team.Abbr]):D4}";
                    var uni = Convert(template, banks, id);
                    added[$"uni{id}.viv"] = uni;
                    var jpg = Picture.SaveJpeg(torf.Draw(TorsOf(UniBank(uni))), 90);
                    var path = Path.Combine(output, Torfs, $"torf{id}.jpg");
                    Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                    File.WriteAllBytes(path, jpg);
                    origins[$"torf{id}"] = source.Game;
                    count[team.Abbr]++;
                }
                if (count[team.Abbr] > before) log?.Report($"  {team.Abbr}: +{count[team.Abbr] - before} ({source.Game})");
            }
        }
        foreach (var team in teams04)
            if (count[team.Abbr] > team.Jerseys) newCounts[team.Abbr] = count[team.Abbr];
        if (added.Count == 0) return 0;

        // jerseys.viv: NHL 2004's files plus the new ones, in its (case-insensitive) name order.
        var items = new List<BigfItem>();
        foreach (var e in base04.Entries)
            if (!added.ContainsKey(e.Name))
            {
                var entry = e;
                items.Add(new BigfItem(e.Name, e.Size, s => base04.CopyTo(entry, s)));
            }
        items.AddRange(added.Select(a => BigfItem.Of(a.Key, a.Value)));
        items.Sort((x, y) => StringComparer.OrdinalIgnoreCase.Compare(x.Name, y.Name));
        var vivPath = Path.Combine(output, JerseysViv);
        Directory.CreateDirectory(Path.GetDirectoryName(vivPath)!);
        using (var fs = new FileStream(vivPath, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20))
            BigfWriter.Write(fs, items);
        return added.Count;
    }

    /// <summary>
    /// jerseys.viv of a successor (NHL 06: on the disc; NHL 07: in the game data zip) and its teams' ART_ by
    /// STEA.ABBR.
    /// </summary>
    private static (byte[] Viv, Dictionary<string, int> Art) ReadSource(Source source)
    {
        if (source.DbIsoPath is { } dbIsoPath)
        {
            Dictionary<string, int> art05;
            using (var dbIso = IsoImage.Open(dbIsoPath))
            using (var dbZip = LegacyImport.OpenGameZip(dbIso, dbIsoPath, out var dbZipStream))
            using (dbZipStream)
                art05 = TeamsOf(LegacyImport.ReadZip(dbZip, DbViv), source.TdbName).ToDictionary(t => t.Abbr, t => t.Art, StringComparer.Ordinal);
            using var discIso = IsoImage.Open(source.IsoPath);
            var loose = discIso.Find("gamedata/jerseys.viv") ?? throw new InvalidDataException($"{source.Game}: gamedata/jerseys.viv missing.");
            using var ls = discIso.OpenRead(loose);
            using var lms = new MemoryStream(checked((int)loose.Size));
            ls.CopyTo(lms);
            return (lms.ToArray(), art05);
        }
        using var iso = IsoImage.Open(source.IsoPath);
        using var zip = LegacyImport.OpenGameZip(iso, source.IsoPath, out var zipStream);
        using var owner = zipStream;
        var art = TeamsOf(LegacyImport.ReadZip(zip, DbViv), source.TdbName).ToDictionary(t => t.Abbr, t => t.Art, StringComparer.Ordinal);
        if (iso.Find("gamedata/jerseys.viv") is { } entry)
        {
            using var s = iso.OpenRead(entry);
            using var ms = new MemoryStream(checked((int)entry.Size));
            s.CopyTo(ms);
            return (ms.ToArray(), art);
        }
        return (LegacyImport.ReadZip(zip, JerseysViv), art);
    }

    /// <summary>db.viv with another roster database (in NHL 2004's format) as nhl2004PC.tdb and nhl2004.tdb.</summary>
    public static byte[] ReplaceRoster(byte[] dbViv, byte[] tdb) =>
        BigfWriter.ToBytes([.. VivArchive.Parse(dbViv).Select(e =>
            e.Name.Equals("nhl2004PC.tdb", StringComparison.OrdinalIgnoreCase) || e.Name.Equals("nhl2004.tdb", StringComparison.OrdinalIgnoreCase)
                ? BigfItem.Of(e.Name, RefPack.Store(tdb))
                : BigfItem.Of(e.Name, dbViv.AsSpan((int)e.Offset, (int)e.Size).ToArray()))]);

    /// <summary>db.viv with one file replaced.</summary>
    public static byte[] ReplaceEntry(byte[] dbViv, string name, byte[] content) =>
        BigfWriter.ToBytes([.. VivArchive.Parse(dbViv).Select(e =>
            e.Name.Equals(name, StringComparison.OrdinalIgnoreCase)
                ? BigfItem.Of(e.Name, RefPack.Store(content))
                : BigfItem.Of(e.Name, dbViv.AsSpan((int)e.Offset, (int)e.Size).ToArray()))]);

    /// <summary>db.viv with STEA.JRSY set for the given teams in every nhl2004*.tdb.</summary>
    public static byte[] SetJerseyCounts(byte[] dbViv, IReadOnlyDictionary<string, int> counts)
    {
        var items = new List<BigfItem>();
        foreach (var e in VivArchive.Parse(dbViv))
        {
            var raw = dbViv.AsSpan((int)e.Offset, (int)e.Size).ToArray();
            if (counts.Count > 0 && e.Name.StartsWith("nhl2004", StringComparison.OrdinalIgnoreCase) && e.Name.EndsWith(".tdb", StringComparison.OrdinalIgnoreCase))
            {
                var tdb = RefPack.Unwrap(raw);
                var stea = Tdb.Read(tdb, "STEA");
                if (stea.TryGetValue("STEA", out var table))
                {
                    for (int r = 0; r < table.Records.Count; r++)
                        if (counts.TryGetValue((string)table.Records[r]["ABBR"], out var n))
                            Tdb.SetNumber(tdb, "STEA", r, "JRSY", n);
                    Tdb.FixChecksums(tdb);
                    raw = RefPack.Store(tdb);
                }
            }
            items.Add(BigfItem.Of(e.Name, raw));
        }
        return BigfWriter.ToBytes(items);
    }

    private static List<Team> TeamsOf(byte[] dbViv, string tdbName)
    {
        var entry = VivArchive.Parse(dbViv).FirstOrDefault(e => e.Name.Equals(tdbName, StringComparison.OrdinalIgnoreCase))
            ?? throw new InvalidDataException($"{tdbName} not found in db.viv.");
        var table = Tdb.Read(RefPack.Unwrap(dbViv.AsSpan((int)entry.Offset, (int)entry.Size).ToArray()), "STEA")["STEA"];
        return [.. table.Records.Select((r, i) => new Team(i, (string)r["ABBR"], (int)(long)r["ART_"], (int)(long)r["JRSY"]))];
    }

    /// <summary>The uniTTTV.fsh bank of an NHL 2004 uniform archive.</summary>
    private static byte[] UniBank(byte[] uniViv)
    {
        var e = VivArchive.Parse(uniViv).First(x => x.Name.StartsWith("uni", StringComparison.OrdinalIgnoreCase));
        return RefPack.Unwrap(uniViv.AsSpan((int)e.Offset, (int)e.Size).ToArray());
    }

    private static Bgra32 TorsOf(byte[] bank) => Fsh.Decode(bank, Fsh.Entries(bank).First(e => e.Name == "TORS"));

    private static Bgra32 Thumb(Bgra32 img) => Picture.Resize(img, 48, 48);

    private static double Distance(Bgra32 a, Bgra32 b)
    {
        long sum = 0;
        for (int i = 0; i < a.Pixels.Length; i++) if ((i & 3) != 3) sum += Math.Abs(a.Pixels[i] - b.Pixels[i]);
        return sum / (double)a.Pixels.Length;
    }

    /// <summary>A new uniTTTV.viv: the template's banks renamed to <paramref name="id"/>, pixels from NHL 06.</summary>
    private static byte[] Convert(byte[] templateViv, byte[][] sources, string id)
    {
        var items = new List<BigfItem>();
        foreach (var e in VivArchive.Parse(templateViv))
        {
            var bank = RefPack.Unwrap(templateViv.AsSpan((int)e.Offset, (int)e.Size).ToArray());
            var kind = e.Name[..^"0000.fsh".Length];
            var result = kind.Equals("glov", StringComparison.OrdinalIgnoreCase) ? bank : ConvertBank(bank, sources);
            items.Add(BigfItem.Of($"{kind}{id}.fsh", RefPack.Store(result)));
        }
        return BigfWriter.ToBytes(items, align: 16);
    }

    internal static byte[] ConvertBank(byte[] template, byte[][] sources)
    {
        var output = (byte[])template.Clone();
        foreach (var entry in Fsh.Entries(template))
        {
            int off = entry.Offset, code = template[off];
            if (code is not (0x60 or 0x61)) continue;
            int w = BinaryPrimitives.ReadUInt16LittleEndian(template.AsSpan(off + 4)), h = BinaryPrimitives.ReadUInt16LittleEndian(template.AsSpan(off + 6));
            int mips = template[off + 15] >> 4;
            int want = 0;
            for (int l = 0, lw = w, lh = h; l <= mips; l++, lw = Math.Max(1, lw / 2), lh = Math.Max(1, lh / 2)) want += Dxt.Size(code, lw, lh);
            var srcName = Rename.GetValueOrDefault(entry.Name, entry.Name);
            byte[]? src = null;
            (int Offset, int Length) found = default;
            foreach (var s in sources)
                if (ShpfEntry(s, srcName) is { } f) { src = s; found = f; break; }
            if (src is null) continue;
            int scode = src[found.Offset];
            int sw = BinaryPrimitives.ReadInt32LittleEndian(src.AsSpan(found.Offset + 24)), sh = BinaryPrimitives.ReadInt32LittleEndian(src.AsSpan(found.Offset + 28));
            byte[] pixels;
            if (scode == code && sw == w && sh == h && found.Length - 32 >= want)
                pixels = src.AsSpan(found.Offset + 32, want).ToArray();
            else
            {
                var img = Fsh.Decode(src, new FshEntry(srcName, found.Offset));
                if (img.Width != w || img.Height != h) img = Picture.Resize(img, w, h);
                if (scode == code && sw == w && sh == h)
                {
                    // Same picture without (enough) mip levels: top level copied, the rest made from it.
                    int top = Dxt.Size(code, w, h);
                    var rest = mips > 0 ? Dxt.EncodeWithMips(Picture.Resize(img, Math.Max(1, w / 2), Math.Max(1, h / 2)), code, mips - 1) : [];
                    pixels = [.. src.AsSpan(found.Offset + 32, top), .. rest];
                }
                else pixels = Dxt.EncodeWithMips(img, code, mips);
            }
            if (pixels.Length != want) throw new InvalidDataException($"jersey texture {entry.Name}: {pixels.Length} bytes, expected {want}.");
            pixels.CopyTo(output, off + 16);
        }
        return output;
    }

    /// <summary>Offset and length (including its 32-byte header) of a named image in an NHL 05/06 ShpF bank.</summary>
    internal static (int Offset, int Length)? ShpfEntry(byte[] d, string name)
    {
        if (d.Length < 16 || !d.AsSpan(0, 4).SequenceEqual("ShpF"u8)) return null;
        int n = BinaryPrimitives.ReadInt32BigEndian(d.AsSpan(8)), p = 16;
        for (int i = 0; i < n; i++)
        {
            int off = BinaryPrimitives.ReadInt32BigEndian(d.AsSpan(p)), size = BinaryPrimitives.ReadInt32BigEndian(d.AsSpan(p + 4));
            int end = d.AsSpan(p + 8).IndexOf((byte)0);
            if (end < 0) return null;
            if (System.Text.Encoding.Latin1.GetString(d, p + 8, end) == name) return (off, size);
            p += 8 + end + 1;
        }
        return null;
    }
}

/// <summary>
/// How NHL 2004's jersey previews (216×128) show the torso texture: for each pixel inside the jersey
/// the texel of TORS (512×512) it shows and a colour fit (preview = a·texel + b per channel), learnt
/// from the game's own 273 preview/texture pairs (tools\scripts\torf_map.py, embedded torfmap.bin).
/// Outside the jersey: the background all previews share, taken from the player's own previews.
///
/// The learnt map is noisy pixel by pixel and one texel per pixel shrinks the 512×512 texture about
/// threefold, which looks grainy. So the map is smoothed over its neighbours (texel position and colour
/// fit; not across UV seams), each pixel averages the texels it covers, and the jersey's outline is
/// blended softly into the background (prototype: tools\scripts\torf_smooth.py).
/// </summary>
public sealed class TorfMap
{
    private const int W = 216, H = 128, T = 512, SmoothRadius = 2, SeamJump = 6, MaxFootprint = 3;
    private readonly byte[] _background;
    private readonly (int Pixel, int Tx, int Ty, int K, float[] A, float[] B)[] _map;

    public TorfMap(Install.Workspace ws)
    {
        using var s = typeof(TorfMap).Assembly.GetManifestResourceStream("SteelBlades.Core.torfmap.bin")
            ?? throw new InvalidOperationException("torfmap.bin missing.");
        using var r = new BinaryReader(s);
        if (r.ReadUInt32() != 0x46524F54 || r.ReadUInt16() != W || r.ReadUInt16() != H) throw new InvalidDataException("torfmap.bin: bad header.");
        int n = r.ReadInt32();
        var raw = new (int Y, int X, int Ty, int Tx, float[] A, float[] B)[n];
        for (int i = 0; i < n; i++)
        {
            int y = r.ReadUInt16(), x = r.ReadUInt16(), ty = r.ReadUInt16(), tx = r.ReadUInt16();
            raw[i] = (y, x, ty, tx, [r.ReadSingle(), r.ReadSingle(), r.ReadSingle()], [r.ReadSingle(), r.ReadSingle(), r.ReadSingle()]);
        }
        _map = Smooth(raw);
        _background = Background(Path.Combine(ws.BaseDir, JerseyImport.Torfs));
    }

    /// <summary>Masked box average over the neighbours; texel positions only where they agree (no UV seam).</summary>
    private static (int, int, int, int, float[], float[])[] Smooth((int Y, int X, int Ty, int Tx, float[] A, float[] B)[] raw)
    {
        var at = new int[W * H];
        Array.Fill(at, -1);
        for (int i = 0; i < raw.Length; i++) at[raw[i].Y * W + raw[i].X] = i;
        var tx = new int[raw.Length];
        var ty = new int[raw.Length];
        var result = new (int, int, int, int, float[], float[])[raw.Length];
        for (int i = 0; i < raw.Length; i++)
        {
            var (y, x, rty, rtx, _, _) = raw[i];
            double sx = 0, sy = 0;
            var a = new double[3];
            var b = new double[3];
            int cnt = 0;
            for (int dy = -SmoothRadius; dy <= SmoothRadius; dy++)
                for (int dx = -SmoothRadius; dx <= SmoothRadius; dx++)
                {
                    int yy = y + dy, xx = x + dx;
                    if (yy < 0 || xx < 0 || yy >= H || xx >= W || at[yy * W + xx] is var j && j < 0) continue;
                    var o = raw[at[yy * W + xx]];
                    sx += o.Tx; sy += o.Ty;
                    for (int c = 0; c < 3; c++) { a[c] += o.A[c]; b[c] += o.B[c]; }
                    cnt++;
                }
            double mx = sx / cnt, my = sy / cnt;
            tx[i] = Math.Abs(mx - rtx) > SeamJump ? rtx : (int)Math.Round(mx);
            ty[i] = Math.Abs(my - rty) > SeamJump ? rty : (int)Math.Round(my);
            result[i] = (y * W + x, 0, 0, 0, [.. a.Select(v => (float)(v / cnt))], [.. b.Select(v => (float)(v / cnt))]);
        }
        // Footprint: half the texel step to the direct neighbours (median), at most MaxFootprint.
        for (int i = 0; i < raw.Length; i++)
        {
            var (y, x, _, _, _, _) = raw[i];
            var steps = new List<int>(4);
            foreach (var (dy, dx) in new[] { (0, 1), (0, -1), (1, 0), (-1, 0) })
            {
                int yy = y + dy, xx = x + dx;
                if (yy < 0 || xx < 0 || yy >= H || xx >= W || at[yy * W + xx] is var j && j < 0) continue;
                steps.Add(Math.Max(Math.Abs(tx[j] - tx[i]), Math.Abs(ty[j] - ty[i])));
            }
            steps.Sort();
            double step = steps.Count == 0 ? 1 : steps.Count % 2 == 1 ? steps[steps.Count / 2] : (steps[steps.Count / 2 - 1] + steps[steps.Count / 2]) / 2.0;
            int k = Math.Clamp((int)Math.Round(step / 2, MidpointRounding.AwayFromZero), 0, MaxFootprint);
            var e = result[i];
            result[i] = (e.Item1, tx[i], ty[i], k, e.Item5, e.Item6);
        }
        return result;
    }

    public Bgra32 Draw(Bgra32 tors)
    {
        if (tors.Width != T || tors.Height != T) tors = Picture.Resize(tors, T, T);
        // summed-area table of the texture (R, G, B)
        var sat = new long[(T + 1) * (T + 1) * 3];
        for (int y = 0; y < T; y++)
            for (int x = 0; x < T; x++)
                for (int c = 0; c < 3; c++)
                    sat[((y + 1) * (T + 1) + x + 1) * 3 + c] = tors.Pixels[(y * T + x) * 4 + 2 - c]
                        + sat[(y * (T + 1) + x + 1) * 3 + c] + sat[((y + 1) * (T + 1) + x) * 3 + c] - sat[(y * (T + 1) + x) * 3 + c];
        long Sum(int y0, int x0, int y1, int x1, int c) =>
            sat[(y1 * (T + 1) + x1) * 3 + c] - sat[(y0 * (T + 1) + x1) * 3 + c] - sat[(y1 * (T + 1) + x0) * 3 + c] + sat[(y0 * (T + 1) + x0) * 3 + c];

        var jersey = new float[W * H * 3];   // R, G, B
        var mask = new bool[W * H];
        foreach (var (pixel, tx, ty, k, a, b) in _map)
        {
            int y0 = Math.Max(0, ty - k), y1 = Math.Min(T, ty + k + 1), x0 = Math.Max(0, tx - k), x1 = Math.Min(T, tx + k + 1);
            float area = (y1 - y0) * (x1 - x0);
            for (int c = 0; c < 3; c++)
                jersey[pixel * 3 + c] = Math.Clamp(a[c] * (Sum(y0, x0, y1, x1, c) / area) + b[c], 0, 255);
            mask[pixel] = true;
        }
        // Soft outline: coverage = share of jersey pixels in the 3×3 neighbourhood; pixels just outside
        // take the mean of their jersey neighbours.
        var px = (byte[])_background.Clone();
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
                int i = y * W + x, inside = 0, all = 0;
                var mean = new float[3];
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                    {
                        int yy = y + dy, xx = x + dx;
                        if (yy < 0 || xx < 0 || yy >= H || xx >= W) continue;
                        all++;
                        int j = yy * W + xx;
                        if (!mask[j]) continue;
                        inside++;
                        for (int c = 0; c < 3; c++) mean[c] += jersey[j * 3 + c];
                    }
                if (inside == 0) continue;
                float cover = (float)inside / all;
                for (int c = 0; c < 3; c++)
                {
                    float v = mask[i] ? jersey[i * 3 + c] : mean[c] / inside;
                    int q = i * 4 + 2 - c;  // pixels are B, G, R, A
                    px[q] = (byte)Math.Clamp(cover * v + (1 - cover) * px[q] + 0.5f, 0, 255);
                }
            }
        return new Bgra32(W, H, px);
    }

    /// <summary>Per pixel the median of NHL 2004's own previews.</summary>
    private static byte[] Background(string dir)
    {
        var hist = new int[W * H * 3 * 256];
        int n = 0;
        foreach (var f in Directory.EnumerateFiles(dir, "torf*.jpg"))
        {
            Bgra32 img;
            try { img = Picture.Load(File.ReadAllBytes(f)); }
            catch (Exception e) when (e is NotSupportedException or FileFormatException or IOException) { continue; }
            if (img.Width != W || img.Height != H) continue;
            n++;
            for (int i = 0; i < W * H; i++)
                for (int c = 0; c < 3; c++) hist[(i * 3 + c) * 256 + img.Pixels[i * 4 + c]]++;
        }
        var px = new byte[W * H * 4];
        for (int i = 0; i < W * H; i++)
        {
            for (int c = 0; c < 3; c++)
            {
                int run = 0, v = 255;
                for (int k = 0; k < 256; k++)
                    if ((run += hist[(i * 3 + c) * 256 + k]) * 2 > n) { v = k; break; }
                px[i * 4 + c] = (byte)v;
            }
            px[i * 4 + 3] = 255;
        }
        return px;
    }
}
