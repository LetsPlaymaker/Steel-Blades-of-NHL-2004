using System.IO.Compression;
using System.Text;
using System.Text.Json;
using SteelBlades.Core.Archives;
using SteelBlades.Core.Iso;
using SteelBlades.Core.Sources;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// The EA Trax menu songs of NHL 2005, NHL 06 and NHL 07 from the player's discs, for NHL 2004's
/// jukebox. All three keep them in the same EA stream format NHL 2004 plays (SCHl, EA-XA; NHL 06/07 at
/// 44.1 kHz, which NHL 2004 plays at the right speed).
///
///  - NHL 2005 disc 2: audio\music\Menu\*.asf; artist, title and album in audio\music\inGame\ditties.nfo
///    ("INFO!", records of 4 + 3×64 bytes), matched by the file's short name (Franz → Franz Ferdinand).
///  - NHL 06/07: audio\streams\menuTune.viv; preload\gaudio.viv|streams.dat lists the songs (title,
///    artist, album, 64 bytes each) and a table (viv offset, 1, song index) ties each file to its record.
///
/// The player picks the soundtrack in the launcher: NHL 2004's own, one of the successors, or all of
/// them. The songs go into the game folder (steelblades\music) and d3d8.dll (music.cpp) puts them into
/// the jukebox list; the menu shows their titles (NHLGlobalEvents.js, <see cref="LegacyImport"/>).
/// </summary>
public static class MusicImport
{
    public sealed record Song(string Game, string Id, string Title, string Artist, string Album, string Sha256);

    public static class Soundtracks
    {
        public const string Original = "2004";
        public const string Nhl05 = "2005";
        public const string Nhl06 = "2006";
        public const string Nhl07 = "2007";
        public const string All = "all";
    }

    /// <summary>In the game folder: the songs and music.txt (original=0/1) for d3d8.dll.</summary>
    public const string GameFolder = @"steelblades\music";

    public static string Dir(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "music");
    private static string ListPath(Install.Workspace ws) => Path.Combine(Dir(ws), "music.json");
    private static string ChoicePath(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "soundtrack.txt");

    public static List<Song> Songs(Install.Workspace ws)
    {
        try { return File.Exists(ListPath(ws)) ? JsonSerializer.Deserialize<List<Song>>(File.ReadAllText(ListPath(ws))) ?? [] : []; }
        catch (JsonException) { return []; }
    }

    public static string SongFile(Install.Workspace ws, Song s) => Path.Combine(Dir(ws), s.Id + ".asf");

    /// <summary>NHL 2004's own soundtrack, each successor with songs, and all together (if there is more than one).</summary>
    public static List<string> Available(Install.Workspace ws)
    {
        var games = Songs(ws).Select(s => s.Game).Distinct().Order().ToList();
        var list = new List<string> { Soundtracks.Original };
        list.AddRange(games);
        if (games.Count > 0) list.Add(Soundtracks.All);
        return list;
    }

    public static string Selected(Install.Workspace ws)
    {
        try
        {
            var choice = File.Exists(ChoicePath(ws)) ? File.ReadAllText(ChoicePath(ws)).Trim() : Soundtracks.Original;
            return Available(ws).Contains(choice) ? choice : Soundtracks.Original;
        }
        catch (IOException) { return Soundtracks.Original; }
    }

    public static void Select(Install.Workspace ws, string choice)
    {
        Directory.CreateDirectory(LegacyImport.Dir(ws));
        File.WriteAllText(ChoicePath(ws), choice);
    }

    /// <summary>The songs the picked soundtrack plays besides (or instead of) NHL 2004's own.</summary>
    public static (List<Song> Songs, bool Original) Picked(Install.Workspace ws)
    {
        var choice = Selected(ws);
        var songs = Songs(ws);
        return choice switch
        {
            Soundtracks.Original => ([], true),
            Soundtracks.All => (songs, true),
            _ => ([.. songs.Where(s => s.Game == choice)], false),
        };
    }

    /// <summary>Game folder files for the picked soundtrack (none for NHL 2004's own).</summary>
    public static IEnumerable<Install.OverlayFile> Overlay(Install.Workspace ws)
    {
        var (songs, original) = Picked(ws);
        if (songs.Count == 0) yield break;
        foreach (var s in songs)
            if (File.Exists(SongFile(ws, s)))
                yield return Install.OverlayFile.FromFile(Path.Combine(GameFolder, s.Id + ".asf"), SongFile(ws, s), s.Sha256, $"legacy:music {s.Game}");
        yield return new Install.OverlayFile(Path.Combine(GameFolder, "music.txt"),
            Encoding.ASCII.GetBytes($"original={(original ? 1 : 0)}\r\n"), "legacy:music choice");
    }

    // ------------------------------------------------------------------ import

    /// <summary>Takes the menu songs of the successor discs into legacy\music (replacing an earlier import).</summary>
    public static int Run(Install.Workspace ws, SourceInventory inv, IProgress<string>? log)
    {
        var dir = Dir(ws);
        if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true);
        Directory.CreateDirectory(dir);
        var all = new List<Song>();
        foreach (var (kind, game) in new[] { (SourceKind.Nhl05Disc2, Soundtracks.Nhl05), (SourceKind.Nhl06Disc, Soundtracks.Nhl06), (SourceKind.Nhl07Disc, Soundtracks.Nhl07) })
        {
            if (inv.Get(kind) is not { } disc) continue;
            try
            {
                using var iso = IsoImage.Open(disc.Path);
                using var zip = LegacyImport.OpenGameZip(iso, disc.Path, out var zipStream);
                using var owner = zipStream;
                var songs = game == Soundtracks.Nhl05 ? Nhl05(zip) : Nhl0607(zip);
                int n = 0;
                foreach (var (title, artist, album, data) in songs)
                {
                    var id = $"nhl{game[2..]}-{++n:D2}";
                    File.WriteAllBytes(Path.Combine(dir, id + ".asf"), data);
                    all.Add(new Song(game, id, title, artist, album, Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(data))));
                }
                log?.Report(UiText.T($"  {Path.GetFileName(disc.Path)}: {n} Songs", $"  {Path.GetFileName(disc.Path)}: {n} songs"));
            }
            catch (Exception e) when (e is InvalidDataException or IOException)
            {
                log?.Report($"  {Path.GetFileName(disc.Path)}: no menu songs ({e.Message})");
            }
        }
        File.WriteAllText(ListPath(ws), JsonSerializer.Serialize(all));
        return all.Count;
    }

    private static string Field(byte[] b, int offset, int length)
    {
        if (offset + length > b.Length) return "";
        int end = Array.IndexOf(b, (byte)0, offset, length);
        return Encoding.Latin1.GetString(b, offset, (end < 0 ? offset + length : end) - offset).Trim().Trim('"').Trim();
    }

    private static string Letters(string s) => new([.. s.ToLowerInvariant().Where(char.IsLetterOrDigit)]);

    /// <summary>NHL 2005: loose files, titles from ditties.nfo matched by the file's short name.</summary>
    private static IEnumerable<(string, string, string, byte[])> Nhl05(ZipArchive zip)
    {
        var nfo = LegacyImport.ReadZip(zip, @"audio\music\inGame\ditties.nfo");
        if (nfo.Length < 8 || Encoding.ASCII.GetString(nfo, 0, 4) != "INFO") throw new InvalidDataException("ditties.nfo: unknown format.");
        var records = new List<(string Artist, string Title, string Album)>();
        for (int p = 8; p + 196 <= nfo.Length; p += 196)
            records.Add((Field(nfo, p + 4, 64), Field(nfo, p + 68, 64), Field(nfo, p + 132, 64)));
        foreach (var entry in zip.Entries
                     .Where(e => e.FullName.Replace('\\', '/').StartsWith("audio/music/Menu/", StringComparison.OrdinalIgnoreCase)
                                 && e.FullName.EndsWith(".asf", StringComparison.OrdinalIgnoreCase))
                     .OrderBy(e => e.FullName, StringComparer.OrdinalIgnoreCase))
        {
            var key = Letters(Path.GetFileNameWithoutExtension(entry.FullName));
            string Artist(string a) => Letters(a.StartsWith("The ", StringComparison.OrdinalIgnoreCase) ? a[4..] : a);
            var match = records.FirstOrDefault(r => r.Artist.Length > 0 && Artist(r.Artist).StartsWith(key));
            if (match.Artist is null) match = records.FirstOrDefault(r => Letters(r.Title).StartsWith(key));
            using var s = entry.Open();
            using var ms = new MemoryStream();
            s.CopyTo(ms);
            yield return match.Artist is null
                ? (Path.GetFileNameWithoutExtension(entry.FullName), "NHL 2005", "", ms.ToArray())
                : (match.Title, match.Artist, match.Album, ms.ToArray());
        }
    }

    /// <summary>NHL 06/07: menuTune.viv, titles from streams.dat.</summary>
    private static IEnumerable<(string, string, string, byte[])> Nhl0607(ZipArchive zip)
    {
        var viv = LegacyImport.ReadZip(zip, @"audio\streams\menuTune.viv");
        var entries = VivArchive.Parse(viv).ToList();
        var gaudio = LegacyImport.ReadZip(zip, @"preload\gaudio.viv");
        var datEntry = VivArchive.Parse(gaudio).FirstOrDefault(e => e.Name.Equals("streams.dat", StringComparison.OrdinalIgnoreCase))
            ?? throw new InvalidDataException("streams.dat not found.");
        var dat = RefPack.Unwrap(gaudio.AsSpan((int)datEntry.Offset, (int)datEntry.Size).ToArray());
        int count = BitConverter.ToInt32(dat, 4);
        var records = Enumerable.Range(0, count)
            .Select(i => (Title: Field(dat, 76 + 192 * i, 64), Artist: Field(dat, 140 + 192 * i, 64), Album: Field(dat, 204 + 192 * i, 64))).ToList();
        // The table: (offset in menuTune.viv, 1, record index) per file, in the archive's order.
        int table = -1;
        if (entries.Count > 0)
            for (int p = 76 + 192 * count; p + 12 <= dat.Length; p += 4)
                if (BitConverter.ToUInt32(dat, p) == (uint)entries[0].Offset && BitConverter.ToInt32(dat, p + 4) == 1) { table = p; break; }
        for (int k = 0; k < entries.Count; k++)
        {
            var e = entries[k];
            int index = k;
            if (table >= 0 && table + 12 * k + 12 <= dat.Length && BitConverter.ToUInt32(dat, table + 12 * k) == (uint)e.Offset)
                index = BitConverter.ToInt32(dat, table + 12 * k + 8);
            var (title, artist, album) = index >= 0 && index < records.Count ? records[index] : (Path.GetFileNameWithoutExtension(e.Name), "", "");
            yield return (title, artist, album, viv.AsSpan((int)e.Offset, (int)e.Size).ToArray());
        }
    }
}
