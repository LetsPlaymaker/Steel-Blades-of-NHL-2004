using System.Buffers.Binary;
using System.Text;
using SteelBlades.Core.Archives;
using SteelBlades.Core.Data;
using SteelBlades.Core.Imaging;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// The player pictures of the match (goal scorer, stars, line changes) for players NHL 2004 has none for.
///
/// These are not the menu photos (faces\med, faces\small) but entries of ugi\gamedata.viv, the archive of the
/// match overlays (fe\portrait.viv holds the same pictures but the game never opens it): one RefPack-packed SHPI bank
/// per player, "PORT", 128×128 ARGB 1555 (format 0x7E). The game builds the name "%s_%c_%04d.fsh" from
/// the surname, the first letter of the first name and ART_ (nhl2004.exe 0x58B204), after replacing
/// " .-'" and some accented letters (0x54EA30, then 0x58B240 with the tables at 0x774C1C / 0x774C34);
/// without such a file it shows Default_Portrait (a silhouette). The archive is not sorted; the new
/// pictures follow NHL 2004's entries. NHL 2005/06/07's photos (portapt.viv, 64×128 with alpha) are scaled to 100×140 and placed at
/// (14, -12): the overlap of the cut-outs with NHL 2004's for the players both games have
/// (tools\scripts\portrait_fit.py).
///
/// One file for every season: the name holds surname and ART_, so the seasons do not get in each other's way.
/// </summary>
public static class PortraitImport
{
    public const string PortraitViv = @"ugi\gamedata.viv";
    private const int Size = 128, PhotoW = 100, PhotoH = 140, PhotoX = 14, PhotoY = -12;

    /// <summary>A successor's photos: portapt.viv and its entry for each (first, last) name, lower case.</summary>
    public sealed record Source(string Game, byte[] PortApt, Dictionary<(string, string), VivEntry> ByName);

    /// <summary>
    /// Writes <paramref name="output"/>\ugi\gamedata.viv with a picture for each player of
    /// <paramref name="seasons"/> (season, roster database, sources in the order to try) who has none.
    /// Returns the number of pictures added; no file when none.
    /// </summary>
    public static int Run(string baseDir, string output, IReadOnlyList<Source> sources,
                          IReadOnlyList<(string Season, byte[] Tdb, string[] Prefer)> seasons, IProgress<string>? log)
    {
        if (sources.Count == 0) return 0;
        using var base04 = VivArchive.Open(Path.Combine(baseDir, PortraitViv));
        var have = base04.Entries.Select(e => e.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var template = RefPack.Unwrap(base04.Read(base04.Entries.First(e => e.Name.Equals("Default_Portrait.fsh", StringComparison.OrdinalIgnoreCase))));
        var added = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        var converted = new Dictionary<(string, string), byte[]>();   // (game, portapt entry) → bank

        foreach (var (season, tdb, prefer) in seasons)
        {
            var order = prefer.Select(g => sources.FirstOrDefault(s => s.Game == g)).OfType<Source>()
                              .Concat(sources.Where(s => !prefer.Contains(s.Game))).ToList();
            int before = added.Count;
            var db = Tdb.Read(tdb, "SPBT", "DPBT");
            foreach (var r in db.Values.SelectMany(t => t.Records))
            {
                string first = (string)r["FNME"], last = (string)r["LNME"];
                int art = (int)(long)r["ART_"];
                if (art <= 0 || art > 9999 || first.Length == 0 || last.Length == 0) continue;
                var name = FileName(last, first, art);
                if (have.Contains(name) || added.ContainsKey(name)) continue;
                var key = (first.ToLowerInvariant(), last.ToLowerInvariant());
                foreach (var src in order)
                {
                    if (!src.ByName.TryGetValue(key, out var entry)) continue;
                    if (!converted.TryGetValue((src.Game, entry.Name), out var bank))
                    {
                        try { bank = Bank(template, Photo(src.PortApt, entry)); }
                        catch (InvalidDataException) { continue; }
                        converted[(src.Game, entry.Name)] = bank;
                    }
                    added[name] = bank;
                    break;
                }
            }
            log?.Report(UiText.T($"  {season}: {added.Count - before} Spielerbilder im Spiel ergänzt", $"  {season}: {added.Count - before} in-match player pictures added"));
        }
        if (added.Count == 0) return 0;

        var items = new List<BigfItem>();
        foreach (var e in base04.Entries)
        {
            var entry = e;
            items.Add(new BigfItem(e.Name, e.Size, s => base04.CopyTo(entry, s)));
        }
        items.AddRange(added.Select(a => BigfItem.Of(a.Key, RefPack.Store(a.Value))));
        var path = Path.Combine(output, PortraitViv);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        using (var fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20))
            BigfWriter.Write(fs, items);
        return added.Count;
    }

    // " .-'" and accented letters as the game replaces them in the surname (0x54EA30) ...
    private static readonly byte[] From1 = [0x20, 0x2E, 0x2D, 0x27, 0xC5, 0xC4, 0xD6, 0xDC, 0xA7, 0xE5, 0xE4, 0xE0, 0xE2,
                                            0xEB, 0xE8, 0xE9, 0xEA, 0xEF, 0xEE, 0xF6, 0xF4, 0xFC, 0xF9, 0xFB, 0xE7, 0x9C];
    private static readonly byte[] To1 = "____AAOU_aaaaeeeeiioouuuc_"u8.ToArray();
    // ... and in the whole name afterwards (0x58B240).
    private static readonly byte[] From2 = [0xA0, 0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC,
                                            0xCD, 0xCE, 0xCF, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD9, 0xDA, 0xDB, 0xDC];
    private static readonly byte[] To2 = "_AAAAAAEEEEIIIIOOOOOUUUU"u8.ToArray();

    /// <summary>The name under which the game looks for a player's picture.</summary>
    public static string FileName(string last, string first, int art)
    {
        var surname = Encoding.Latin1.GetBytes(last);
        for (int i = 0; i < surname.Length; i++)
            if (Array.IndexOf(From1, surname[i]) is var k and >= 0) surname[i] = To1[k];
        var name = Encoding.Latin1.GetBytes($"{Encoding.Latin1.GetString(surname)}_{first[0]}_{art:D4}.fsh");
        for (int i = 0; i < name.Length; i++)
            if (Array.IndexOf(From2, name[i]) is var k and >= 0) name[i] = To2[k];
        return Encoding.Latin1.GetString(name);
    }

    /// <summary>NNNN.big of portapt.viv: a packed archive with NNNN.fsh, one 64×128 BGRA picture.</summary>
    private static Bgra32 Photo(byte[] portApt, VivEntry entry)
    {
        var big = RefPack.Unwrap(portApt.AsSpan((int)entry.Offset, (int)entry.Size).ToArray());
        var fshEntry = VivArchive.Parse(big).FirstOrDefault(e => e.Name.EndsWith(".fsh", StringComparison.OrdinalIgnoreCase))
            ?? throw new InvalidDataException($"{entry.Name}: no picture inside.");
        var fsh = RefPack.Unwrap(big.AsSpan((int)fshEntry.Offset, (int)fshEntry.Size).ToArray());
        var images = Fsh.Entries(fsh);
        if (images.Count == 0) throw new InvalidDataException($"{entry.Name}: empty picture bank.");
        return Fsh.Decode(fsh, images[0]);
    }

    /// <summary>NHL 2004's PORT bank (template: Default_Portrait) with the photo in its frame.</summary>
    private static byte[] Bank(byte[] template, Bgra32 photo)
    {
        const int pixels = 48;   // SHPI header 16, directory 16, image header 16
        if (template.Length < pixels + Size * Size * 2 || template[32] != 0x7E)
            throw new InvalidDataException("Default_Portrait.fsh: unexpected picture format.");
        var scaled = Picture.Resize(photo, PhotoW, PhotoH);
        var bank = (byte[])template.Clone();
        for (int y = 0; y < Size; y++)
            for (int x = 0; x < Size; x++)
            {
                int sx = x - PhotoX, sy = y - PhotoY;
                ushort v = 0;
                if (sx >= 0 && sy >= 0 && sx < PhotoW && sy < PhotoH)
                {
                    int s = (sy * PhotoW + sx) * 4;
                    if (scaled.Pixels[s + 3] >= 128)
                        v = (ushort)(0x8000 | (scaled.Pixels[s + 2] >> 3) << 10 | (scaled.Pixels[s + 1] >> 3) << 5 | scaled.Pixels[s] >> 3);
                }
                BinaryPrimitives.WriteUInt16LittleEndian(bank.AsSpan(pixels + (y * Size + x) * 2), v);
            }
        return bank;
    }
}
