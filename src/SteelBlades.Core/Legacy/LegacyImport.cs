using System.IO.Compression;
using System.Text.Json;
using SteelBlades.Core.Archives;
using SteelBlades.Core.Data;
using SteelBlades.Core.Imaging;
using SteelBlades.Core.Iso;
using SteelBlades.Core.Sources;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// Optional import from the successors on the same engine (NHL 2005, NHL 06, NHL 07), when the player
/// puts their disc images into DISCS. Nothing of these games is shipped: the launcher converts
/// what it needs from the player's own files into <c>legacy\</c> of the workspace, and both
/// profiles take it from there (<see cref="Install.ProfileOverlay"/>).
///
/// Jerseys (NHL 06 only): see <see cref="JerseyImport"/>.
///
/// Portraits: NHL 2004 has a photo for 1146 of its 2512 players. NHL 2005 and NHL 06 keep the same
/// picture numbers (ART_ in the SPBT table of the PC databases nhl200xPC.tdb) and have 1355 photos each,
/// so a player without a photo gets the one NHL 2005 (else NHL 06, else NHL 07) has for him, matched by name.
/// Both store them as 64×128 pictures with a transparent
/// background; they are framed like NHL 2004's (88×124, grey studio background taken from NHL 2004's
/// own photos, 1-pixel black border) and saved as JPEG in faces\med and faces\small (33×46).
/// </summary>
public static class LegacyImport
{
    /// <summary>Raise when the output changes, so existing caches are rebuilt.</summary>
    private const int Version = 39;  // 39: NHL 2005 disc 1: masks, 3D faces, German PA names, centre ice 2004/05 and the gold shield; 38: up to 15 jerseys per team, NHL 2005 disc 1 jerseys (JerseyImport.Picks05); 37: English announcer with NHL 06/07's names (RinkSpeechImport.RunEnglish07); 36: German announcer keeps NHL 2004's take attributes (speech stayed silent); 35: German arena announcer (RinkSpeechImport); 34: new faces at 256x256 (FaceImport.HdSize); 33: HD pucks, equipment from NHL 06/07 (EquipmentImport); 32: HD ice (IceImport); 26: NHL 06 commentary names repacked (MicroTalk); 27: spliced names (Crosby ...) ; 28: in-match pictures; 29: spliced names of 2006-07; 30: 43 more; 31: career statistics up to the season before the roster season (the game year follows it)

    public const string FacesMed = @"fe\nhl\images2\faces\med";
    public const string FacesSmall = @"fe\nhl\images2\faces\small";
    private const int MedW = 88, MedH = 124, SmallW = 33, SmallH = 46;

    public static string Dir(Install.Workspace ws) => Path.Combine(ws.Root, "legacy");
    private static string StampPath(Install.Workspace ws) => Path.Combine(Dir(ws), "stamp.json");

    private sealed record Stamp(int Version, List<string> Sources, int Portraits, int Jerseys = 0);

    /// <summary>Files the profiles get from the import: game-relative path, file on disk, SHA-256 (from hashes.json).</summary>
    public static IEnumerable<(string GamePath, string File, string Sha256)> Files(Install.Workspace ws)
    {
        var hashesPath = Path.Combine(Dir(ws), "hashes.json");
        if (!File.Exists(StampPath(ws)) || !File.Exists(hashesPath)) yield break;
        var root = Path.Combine(Dir(ws), "game");
        Dictionary<string, string>? hashes;
        try { hashes = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(hashesPath)); }
        catch (JsonException) { yield break; }
        foreach (var (rel, sha) in (hashes ?? []).OrderBy(h => h.Key, StringComparer.OrdinalIgnoreCase))
        {
            var file = Path.Combine(root, rel);
            if (File.Exists(file)) yield return (rel, file, sha);
        }
    }

    /// <summary>
    /// Everything the profiles get from the import: the converted files on disk and, when the player
    /// picked another season's rosters or jerseys were added, db\db.viv (NHL 2004's, with that roster
    /// database and the new jersey counts).
    /// </summary>
    public static IEnumerable<Install.OverlayFile> Overlay(Install.Workspace ws, Install.GameProfile profile)
    {
        var files = Files(ws).ToList();
        foreach (var f in files) yield return Install.OverlayFile.FromFile(f.GamePath, f.File, f.Sha256, "legacy:nhl05/06/07");
        if (UniformNames(ws, files.Select(f => f.GamePath)) is { } uniforms) yield return uniforms;
        foreach (var page in RosterSeasonLabels(ws)) yield return page;
        foreach (var song in MusicImport.Overlay(ws)) yield return song;
        foreach (var page in SongTitles(ws)) yield return page;
        var counts = JerseyCounts(ws);
        var roster = SelectedRoster(ws);
        // An own roster (UserRosters): heads and masks of the season its picture numbers were matched to;
        // logos, ice, announcer and game year stay NHL 2004's.
        bool own = UserRosters.IsOwn(roster);
        var looks = own ? UserRosters.LooksSeason(ws, roster) : roster;
        var season = own ? Rosters.Original : roster;
        if (MaskImport.Overlay(ws, looks) is { } masks) yield return masks;
        if (FaceImport.Overlay(ws, looks) is { } faces) yield return faces;
        foreach (var logo in LogoImport.Overlay(ws, season)) yield return logo;
        if (IceImport.Overlay(ws, season) is { } hdIce) yield return hdIce;
        if (EquipmentImport.Overlay(ws) is { } equipment) yield return equipment;
        foreach (var speech in RinkSpeechImport.Overlay(ws)) yield return speech;
        if (season != Rosters.Original)
            foreach (var bankFile in CommentaryImport.Overlay(ws)) yield return bankFile;
        // Saved games of one season refer to its players by number: each season has its own folder
        // in saves (read by d3d8.dll, userdata.cpp).
        if (roster != Rosters.Original)
            yield return new Install.OverlayFile(SavesFile, System.Text.Encoding.ASCII.GetBytes(SavesFolderName(ws, profile)), "legacy:saves folder");
        // The game year follows the season (d3d8.dll seasonyear.cpp): 2005/06 rosters, the game starts in October 2005.
        if (season != Rosters.Original)
            yield return new Install.OverlayFile(YearFile, System.Text.Encoding.ASCII.GetBytes(StartYear(roster).ToString(System.Globalization.CultureInfo.InvariantCulture)), "legacy:season year");
        var rosterFile = season == Rosters.Original ? null : RosterPath(ws, roster);
        if (rosterFile is not null && !File.Exists(rosterFile)) rosterFile = null;
        if (counts.Count == 0 && rosterFile is null && !own) yield break;
        var dbViv = File.ReadAllBytes(Path.Combine(ws.BaseDir, JerseyImport.DbViv));
        if (own)
        {
            // The jersey counts are in it already, by team slot (UserRosters.KeepTeamLooks).
            yield return new Install.OverlayFile(JerseyImport.DbViv, UserRosters.Apply(ws, roster, dbViv),
                $"legacy:own roster {UserRosters.Label(ws, roster)}");
            yield break;
        }
        if (rosterFile is not null) dbViv = JerseyImport.ReplaceRoster(dbViv, File.ReadAllBytes(rosterFile));
        if (rosterFile is not null && File.Exists(StatsPath(ws, roster)))
            dbViv = JerseyImport.ReplaceEntry(dbViv, StatsImport.StatsTdb, File.ReadAllBytes(StatsPath(ws, roster)));
        yield return new Install.OverlayFile(JerseyImport.DbViv, JerseyImport.SetJerseyCounts(dbViv, counts),
            rosterFile is null ? "legacy:jersey counts" : $"legacy:rosters {roster}");
    }

    private const string UniformsJs = @"fe\nhl\js\uniforms_interface.js";
    /// <summary>
    /// The jukebox names a song from a folder "Imported Menu Tune" with its file name as the artist
    /// (nhl07-03). The chyron shows title, artist and album of the imported soundtracks instead: on a new
    /// song (NHLGlobalEvents.js) and when the main menu opens (offline_home.html).
    /// </summary>
    private static readonly (string Path, string Anchor, string Call)[] ChyronPages =
    [
        (@"fe\nhl\js\NHLGlobalEvents.js", "function OnSongInfoChanged()", "\tSystem.GUI.setChyronInfo(artist, title, album);"),
        (@"fe\nhl\html\offline_home.html", "\tfunction showChyron()", "\t\tSystem.GUI.setChyronInfo(artist, title, album);"),
    ];

    private static IEnumerable<Install.OverlayFile> SongTitles(Install.Workspace ws)
    {
        var (songs, _) = MusicImport.Picked(ws);
        if (songs.Count == 0) yield break;
        static string Q(string s) => "'" + s.Replace("\\", "\\\\").Replace("'", "\\'") + "'";
        var table = string.Join(",\r\n", songs.Select(s => $"\t{Q(s.Id)}: [{Q(s.Title)}, {Q(s.Artist)}, {Q(s.Album)}]"));
        var helper = "// Steel Blades: titles of the soundtracks imported from NHL 2005/06/07.\r\n" +
                     $"var sbSongs = {{\r\n{table}\r\n}};\r\n";
        foreach (var (path, anchor, call) in ChyronPages)
        {
            var file = Path.Combine(ws.BaseDir, path);
            if (!File.Exists(file)) continue;
            var text = File.ReadAllText(file, System.Text.Encoding.Latin1);
            if (text.Split(call).Length != 2 || text.Split(anchor).Length != 2) continue;  // another version of the page
            var indent = call[..(call.Length - call.TrimStart('\t').Length)];
            var lookup = indent + "var sbSong = sbSongs[String(artist).toLowerCase().replace(/^.*[\\\\\\/]/, '').replace(/\\.asf$/, '')];\r\n" +
                         indent + "if (sbSong) { title = '\"' + sbSong[0] + '\"'; artist = sbSong[1]; album = sbSong[2]; }\r\n" + call;
            text = text.Replace(call, lookup).Replace(anchor, helper + "\r\n" + anchor);
            yield return new Install.OverlayFile(path, System.Text.Encoding.Latin1.GetBytes(text), "legacy:song titles");
        }
    }

    /// <summary>
    /// Dynasty and franchise setup: "Starting Rosters" offers Current, Default and Fantasy Draft. The game
    /// loads its database once at start, so the season is picked in the launcher; when other seasons are
    /// available, Current and Default show the loaded one: "Default (2006/07)".
    /// </summary>
    private static IEnumerable<Install.OverlayFile> RosterSeasonLabels(Install.Workspace ws)
    {
        if (AvailableRosters(ws).Count < 2) yield break;
        var picked = SelectedRoster(ws);
        var season = UserRosters.IsOwn(picked) ? UserRosters.Label(ws, picked).Replace("'", "") : picked.Replace('-', '/');
        const string list = "aStartingRosters = oLeagueCreate.GetRosterTypeList().split(',');";
        var label = list + "\r\n\tfor (var sbI = 1; sbI < aStartingRosters.length; sbI += 2)\r\n" +
                    "\t\tif (sbI < 4) aStartingRosters[sbI] = aStartingRosters[sbI] + ' (" + season + ")';  // Steel Blades: loaded roster season";
        foreach (var page in new[] { @"fe\nhl\js\dynasty_rule_setup_interface.js", @"fe\nhl\js\franchise_rule_interface.js" })
        {
            var path = Path.Combine(ws.BaseDir, page);
            if (!File.Exists(path)) continue;
            var text = File.ReadAllText(path, System.Text.Encoding.Latin1);
            if (text.Split(list).Length != 2) continue;  // another version of the page
            yield return new Install.OverlayFile(page, System.Text.Encoding.Latin1.GetBytes(text.Replace(list, label)), "legacy:roster season label");
        }
    }

    /// <summary>
    /// The uniform choice shows where an imported jersey comes from: "Vintage 5 (NHL 06)", "Home 2 (NHL 07)". The names come
    /// from the game (GetJerseyNames); the previews' file names (GetJerseyLogos, torfTTTV.gif) tell
    /// which ones are imported.
    /// </summary>
    private static Install.OverlayFile? UniformNames(Install.Workspace ws, IEnumerable<string> gamePaths)
    {
        var torfs = gamePaths.Where(p => p.StartsWith(JerseyImport.Torfs + @"\", StringComparison.OrdinalIgnoreCase))
            .Select(p => Path.GetFileNameWithoutExtension(p).ToLowerInvariant()).Order().ToList();
        var js = Path.Combine(ws.BaseDir, UniformsJs);
        if (torfs.Count == 0 || !File.Exists(js)) return null;
        var text = File.ReadAllText(js, System.Text.Encoding.Latin1);
        const string home = "arHomeJerseyNames = oGameData.GetJerseyNames(0).split(',');";
        const string away = "arAwayJerseyNames = oGameData.GetJerseyNames(1).split(',');";
        if (text.Split(home).Length != 3 || text.Split(away).Length != 3) return null;  // another version of the page
        Dictionary<string, string> origins = [];
        try
        {
            var path = Path.Combine(Dir(ws), "jersey-origins.json");
            if (File.Exists(path)) origins = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(path)) ?? [];
        }
        catch (JsonException) { }
        origins = new(origins, StringComparer.OrdinalIgnoreCase);
        var table = string.Join(",", torfs.Select(t => $"\"{t}\":\"{origins.GetValueOrDefault(t, "NHL 06")}\""));
        var helper = "// Steel Blades: imported jerseys show the game they come from.\r\n" +
                     $"var sbJerseySource = {{{table}}};\r\n" +
                     "function sbJerseyNames(names, imgs)\r\n{\r\n" +
                     "\tfor (var i = 0; imgs != null && i < names.length && i < imgs.length; i++)\r\n\t{\r\n" +
                     "\t\tvar k = imgs[i].toLowerCase().replace(/\\.(gif|jpg)$/, '');\r\n" +
                     // past the game's nine names the list goes on with other words ("Basic", "Skating"): count on
                     "\t\tif (i > 0 && (names[i] == null || !/Jersey|Vintage/.test(names[i])))\r\n\t\t{\r\n" +
                     "\t\t\tvar m = /Vintage (\\d+)/.exec(names[i - 1]);\r\n" +
                     "\t\t\tnames[i] = 'Vintage ' + (m ? parseInt(m[1], 10) + 1 : 1);\r\n\t\t}\r\n" +
                     "\t\tif (sbJerseySource[k]) names[i] = names[i] + ' (' + sbJerseySource[k] + ')';\r\n\t}\r\n" +
                     "\treturn names;\r\n}\r\n\r\n";
        text = helper + text
            .Replace(home, "arHomeJerseyNames = sbJerseyNames(oGameData.GetJerseyNames(0).split(','), arHomeJerseyImgs);")
            .Replace(away, "arAwayJerseyNames = sbJerseyNames(oGameData.GetJerseyNames(1).split(','), arAwayJerseyImgs);");
        return new Install.OverlayFile(UniformsJs, System.Text.Encoding.Latin1.GetBytes(text), "legacy:uniform names");
    }

    // ------------------------------------------------------------------ roster choice

    /// <summary>Seasons the player can pick: NHL 2004's own and those converted from the successors.</summary>
    public static class Rosters
    {
        public const string Original = "2003-04";
        public const string Nhl04Update = "2003-04-update";
        public const string Nhl05 = "2004-05";
        public const string Nhl06 = "2005-06";
        public const string Nhl07 = "2006-07";
    }

    /// <summary>Next to the game: the folder in saves the game uses (see d3d8 userdata.cpp).</summary>
    public const string SavesFile = "steelblades-saves.txt";

    /// <summary>Next to the game: the year its first season starts in (see d3d8 seasonyear.cpp).</summary>
    public const string YearFile = "steelblades-year.txt";

    /// <summary>The year a roster season starts in ("2005-06" -> 2005, "2003-04-update" -> 2003).</summary>
    public static int StartYear(string roster) => int.Parse(roster[..4], System.Globalization.CultureInfo.InvariantCulture);

    /// <summary>The folder in saves for the profile with the picked roster season ("classic", "classic-2005-06").</summary>
    public static string SavesFolderName(Install.Workspace ws, Install.GameProfile profile)
    {
        var roster = SelectedRoster(ws);
        var id = Install.Workspace.ProfileId(profile);
        return roster == Rosters.Original ? id : $"{id}-{roster}";
    }

    /// <summary>The saves folder the game uses now (it depends on the roster season).</summary>
    public static string SavesDir(Install.Workspace ws, Install.GameProfile profile) =>
        Path.Combine(ws.Root, "saves", SavesFolderName(ws, profile));

    private static string RosterPath(Install.Workspace ws, string season) => Path.Combine(Dir(ws), "rosters", $"{season}.tdb");

    /// <summary>The converted roster database of a season of NHL 2005/06/07 (or EA's NHL 2004 update).</summary>
    internal static string RosterFile(Install.Workspace ws, string season) => RosterPath(ws, season);
    private static string StatsPath(Install.Workspace ws, string season) => Path.Combine(Dir(ws), "stats", $"{season}.tdb");
    private static string RosterChoicePath(Install.Workspace ws) => Path.Combine(Dir(ws), "roster.txt");

    /// <summary>
    /// The seasons available: always NHL 2004's, plus those converted from discs in DISCS, plus the player's
    /// own roster files (<see cref="UserRosters"/>, ids "own-…").
    /// </summary>
    public static List<string> AvailableRosters(Install.Workspace ws) =>
        [Rosters.Original, .. new[] { Rosters.Nhl04Update, Rosters.Nhl05, Rosters.Nhl06, Rosters.Nhl07 }.Where(r => File.Exists(RosterPath(ws, r))),
         .. UserRosters.Entries(ws).Select(e => e.Id)];

    private static string UpdateMonthPath(Install.Workspace ws) => Path.Combine(Dir(ws), "update-month.txt");

    /// <summary>Month of the NHL 2004 roster update the season "2003-04-update" comes from ("2004-03"), or null.</summary>
    public static string? RosterUpdateMonth(Install.Workspace ws)
    {
        try { return File.Exists(UpdateMonthPath(ws)) && File.ReadAllText(UpdateMonthPath(ws)).Trim() is { Length: > 0 } m ? m : null; }
        catch (IOException) { return null; }
    }

    /// <summary>The latest of EA's NHL 2004 roster updates in DISCS (they build on each other).</summary>
    public static SourceFile? LatestRosterUpdate04(SourceInventory inv) =>
        inv.Files.Where(f => f.Kind == SourceKind.Nhl04RosterUpdate).MaxBy(f => f.Detail.Split('|')[1]);

    /// <summary>The bytes of a roster update file: the file itself or its entry in the zip it came in.</summary>
    private static byte[] UpdateBytes(SourceFile f)
    {
        var entry = f.Detail.Split('|')[0];
        if (!f.Path.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)) return File.ReadAllBytes(f.Path);
        using var zip = ZipFile.OpenRead(f.Path);
        using var s = zip.GetEntry(entry)?.Open() ?? throw new InvalidDataException($"{Path.GetFileName(f.Path)}: '{entry}' missing.");
        using var ms = new MemoryStream();
        s.CopyTo(ms);
        return ms.ToArray();
    }

    /// <summary>nhl2005PC.tdb of EA's NHL 2005 update (db.viv).</summary>
    private static byte[]? RosterUpdate05(SourceFile f)
    {
        try { return TdbBytes(UpdateBytes(f), "nhl2005PC.tdb"); }
        catch (InvalidDataException) { return null; }
    }

    /// <summary>
    /// NHL 2004's database with the tables of an NHL 2004 roster update (.ros): ROST (who plays where, lines,
    /// numbers), FREE (free agents) and DPBT/DPAI/DGAI, 200 places NHL 2004 ships as "Roster PlaceHolder"
    /// that the updates fill with the season's rookies and call-ups. The game itself loads such a file
    /// from My Documents; here it becomes a season of its own. PORT is set for the photos there are.
    /// </summary>
    private static byte[]? RosterUpdate04(byte[] tdb04, SourceFile f, Func<int, bool> hasPhoto, IProgress<string>? log)
    {
        var db = TdbFile.Parse(tdb04);
        var update = TdbFile.Parse(UpdateBytes(f));
        foreach (var t in update.Tables)
        {
            if (!db.Contains(t.Name) || !db[t.Name].FieldBytes.AsSpan().SequenceEqual(t.FieldBytes) || t.Records.Count > db[t.Name].Capacity)
            {
                log?.Report($"  {Path.GetFileName(f.Path)}: table {t.Name} does not fit NHL 2004's, update left out");
                return null;
            }
            db[t.Name].Records = t.Records;
        }
        foreach (var name in new[] { "SPBT", "DPBT" })
        {
            var table = db[name];
            if (!table.Has("PORT")) continue;
            table.Records = [.. table.Records.Select(r =>
            {
                var row = table.Fields.ToDictionary(x => x.Name, x => table.Get(r, x));
                row["PORT"] = hasPhoto((int)(long)row["ART_"]) ? 1L : 0L;
                return table.Make(row);
            })];
        }
        log?.Report(UiText.T($"  Kader 2003/04: Update {f.Detail.Split('|')[1]} ({Path.GetFileName(f.Path)})", $"  2003/04 rosters: update {f.Detail.Split('|')[1]} ({Path.GetFileName(f.Path)})"));
        return db.ToBytes();
    }

    public static string SelectedRoster(Install.Workspace ws)
    {
        try
        {
            var choice = File.Exists(RosterChoicePath(ws)) ? File.ReadAllText(RosterChoicePath(ws)).Trim() : Rosters.Original;
            return AvailableRosters(ws).Contains(choice) ? choice : Rosters.Original;
        }
        catch (IOException) { return Rosters.Original; }
    }

    /// <summary>Picks the season both games play with; the profiles are rebuilt at the next start.</summary>
    public static void SelectRoster(Install.Workspace ws, string season)
    {
        Directory.CreateDirectory(Dir(ws));
        File.WriteAllText(RosterChoicePath(ws), season);
    }

    /// <summary>Jerseys per team (abbreviation) of the import, for the own rosters (UserRosters).</summary>
    internal static Dictionary<string, int> JerseyCountsOf(Install.Workspace ws) => JerseyCounts(ws);

    private static Dictionary<string, int> JerseyCounts(Install.Workspace ws)
    {
        var path = Path.Combine(Dir(ws), "jerseys.json");
        if (!File.Exists(StampPath(ws)) || !File.Exists(path)) return [];
        try { return JsonSerializer.Deserialize<Dictionary<string, int>>(File.ReadAllText(path)) ?? []; }
        catch (JsonException) { return []; }
    }

    /// <summary>The successor discs found in DISCS, in the order they are used.</summary>
    public static List<SourceFile> Sources(SourceInventory inv) =>
        [.. new[] { SourceKind.Nhl05Disc2, SourceKind.Nhl06Disc, SourceKind.Nhl07Disc, SourceKind.Nhl05RosterUpdate, SourceKind.Nhl05Disc1 }.Select(inv.Get).OfType<SourceFile>(),
         .. LatestRosterUpdate04(inv) is { } u ? new[] { u } : []];

    /// <summary>
    /// False when DISCS holds successor discs the import was not built from, or the import comes from an
    /// older Steel Blades (an update that adds content, such as the music in 1.1). Cheap: no disc is read.
    /// </summary>
    public static bool IsCurrent(Install.Workspace ws, SourceInventory inv)
    {
        var sources = Sources(inv);
        if (sources.Count == 0) return true;
        var stamp = ReadStamp(ws);
        return stamp is not null && stamp.Version == Version && stamp.Sources.SequenceEqual(sources.Select(Identity));
    }

    /// <summary>
    /// Brings the import up to date with the discs in DISCS. Without any, an earlier import is kept
    /// (the player may have removed the images to save space). Returns the number of portraits.
    /// </summary>
    public static int EnsureCurrent(Install.Workspace ws, SourceInventory inv, IProgress<string>? log = null)
    {
        int portraits = EnsureImport(ws, inv, log);
        // Own roster files: their picture numbers follow the import.
        foreach (var problem in UserRosters.Refresh(ws, inv.Folder, log)) log?.Report(problem);
        return portraits;
    }

    private static int EnsureImport(Install.Workspace ws, SourceInventory inv, IProgress<string>? log)
    {
        var sources = Sources(inv);
        var stamp = ReadStamp(ws);
        if (sources.Count == 0) return stamp?.Portraits ?? 0;
        var ids = sources.Select(Identity).ToList();
        if (stamp is not null && stamp.Version == Version && stamp.Sources.SequenceEqual(ids)) return stamp.Portraits;

        log?.Report(UiText.T("Zusätzliche Spielerfotos und Kader aus NHL 05/06/07 werden übernommen …", "Taking extra player photos and rosters from NHL 05/06/07 …"));
        var output = Path.Combine(Dir(ws), "game.partial");
        if (Directory.Exists(output)) Directory.Delete(output, recursive: true);
        // NHL 2005 first: its photos are from the season closer to NHL 2004's. NHL 06, then NHL 07 fill the rest.
        var have = ExistingPortraits(ws);
        var dbViv04 = File.ReadAllBytes(Path.Combine(ws.BaseDir, JerseyImport.DbViv));
        var tdb04 = TdbBytes(dbViv04, "nhl2004PC.tdb");
        var players04 = Players(Tdb.Read(tdb04, "SPBT"));
        var background = Background(ws);
        int portraits = 0;
        var rosters = new List<(string Season, byte[] Tdb)>();
        var gameStats = new Dictionary<string, (byte[] Tdb, byte[] Stats)>();
        var maskSources = new List<MaskImport.Source>();
        var faceSources = new List<FaceImport.Source>();
        var pictureSources = new List<PortraitImport.Source>();
        foreach (var (kind, season) in new[] { (SourceKind.Nhl05Disc2, Rosters.Nhl05), (SourceKind.Nhl06Disc, Rosters.Nhl06), (SourceKind.Nhl07Disc, Rosters.Nhl07) })
            if (inv.Get(kind) is { } disc)
            {
                var game = kind switch { SourceKind.Nhl05Disc2 => "NHL 2005", SourceKind.Nhl06Disc => "NHL 06", _ => "NHL 07" };
                var (n, extra, tdb, stats, discPictures) = Portraits(game, disc.Path, output, have, players04, background, log);
                pictureSources.Add(discPictures);
                // NHL 2005: EA's October 2004 update has the signings of the summer (only teams and numbers change).
                if (kind == SourceKind.Nhl05Disc2 && inv.Get(SourceKind.Nhl05RosterUpdate) is { } update05 && RosterUpdate05(update05) is { } tdb05)
                {
                    log?.Report(UiText.T($"  Kader 2004/05: Update Oktober 2004 ({Path.GetFileName(update05.Path)})", $"  2004/05 rosters: October 2004 update ({Path.GetFileName(update05.Path)})"));
                    tdb = tdb05;
                    try { stats = TdbBytes(UpdateBytes(update05), StatsImport.StatsTdb); } catch (InvalidDataException) { }
                }
                if (stats is not null) gameStats[season] = (tdb, stats);
                log?.Report(UiText.T($"  {Path.GetFileName(disc.Path)}: {n} Fotos (+{extra} neue Spieler)", $"  {Path.GetFileName(disc.Path)}: {n} photos (+{extra} new players)"));
                portraits += n;
                rosters.Add((season, tdb));
                // NHL 2005 keeps masks and 3D faces on disc 1, its database on disc 2.
                var gameDisc = kind == SourceKind.Nhl05Disc2 ? inv.Get(SourceKind.Nhl05Disc1)?.Path : disc.Path;
                if (gameDisc is not null && GameDataViv(gameDisc, "goalies.viv") is { } goalies) maskSources.Add(new(season, Path.GetFileName(gameDisc), tdb, goalies));
                if (gameDisc is not null && GameDataViv(gameDisc, "faces.viv") is { } faces)
                    faceSources.Add(new(game, tdb, faces));
            }

        // Rosters: converted after all photos are known (a new player's photo sets his PORT flag).
        var rosterDir = Path.Combine(Dir(ws), "rosters");
        if (Directory.Exists(rosterDir)) Directory.Delete(rosterDir, recursive: true);
        Directory.CreateDirectory(rosterDir);
        // Newest first: a later season gives the rookies an earlier game left out (RosterAdditions).
        var converted = new Dictionary<string, byte[]>();
        // Announcer names: NHL 2004's bank, with NHL 06's (same announcer) for the players NHL 2004 lacks.
        var bankPath = Path.Combine(ws.BaseDir, CommentaryImport.IdxPath);
        var bank = File.Exists(bankPath) ? CommentaryNames.Bank(File.ReadAllBytes(bankPath)) : null;
        var disc06 = inv.Get(SourceKind.Nhl06Disc);
        var idx06 = bank is not null && disc06 is not null ? GameFile(disc06.Path, CommentaryImport.Nhl06Idx) : null;
        if (bank is not null && idx06 is not null) bank.UnionWith(CommentaryImport.Bank06(idx06));
        var voices = new CommentaryNames.Voices(tdb04, bank, rosters.Select(r => r.Tdb).ToList());
        foreach (var (season, tdb) in Enumerable.Reverse(rosters))
        {
            log?.Report(UiText.T($"Kader {season} wird umgewandelt …", $"Converting the {season} rosters …"));
            var donor = converted.Values.FirstOrDefault();
            converted[season] = Commentary(voices, LogoImport.RenameTeams(
                RosterImport.Convert(tdb04, tdb, have.Contains, log, RosterAdditions.BySeason.GetValueOrDefault(season), donor), season), log);
            File.WriteAllBytes(RosterPath(ws, season), converted[season]);
        }
        // Career statistics of each season's own game, matched to its players (StatsImport).
        var statsDir = Path.Combine(Dir(ws), "stats");
        if (Directory.Exists(statsDir)) Directory.Delete(statsDir, recursive: true);
        Directory.CreateDirectory(statsDir);
        var stats04 = TdbBytes(dbViv04, StatsImport.StatsTdb);
        foreach (var (season, bytes) in converted)
            if (gameStats.TryGetValue(season, out var own))
            {
                (byte[], byte[])? donorStats = RosterAdditions.BySeason.ContainsKey(season) && gameStats.TryGetValue(Rosters.Nhl07, out var d07) && season != Rosters.Nhl07 ? d07 : null;
                log?.Report(UiText.T($"Statistiken {season} …", $"Statistics {season} …"));
                File.WriteAllBytes(StatsPath(ws, season), StatsImport.Build(stats04, bytes, own, donorStats, int.Parse(season[..4]) + 1, log));
            }

        // NHL 2004 itself: EA's last roster update of the season (trades up to March 2004, the rookies).
        if (LatestRosterUpdate04(inv) is { } update04 && RosterUpdate04(tdb04, update04, have.Contains, log) is { } tdbUpdate0)
        {
            var tdbUpdate = Commentary(voices, tdbUpdate0, log);
            File.WriteAllBytes(RosterPath(ws, Rosters.Nhl04Update), tdbUpdate);
            rosters.Insert(0, (Rosters.Nhl04Update, tdbUpdate));
        }
        if (idx06 is not null && disc06 is not null)
        {
            var wanted = rosters.SelectMany(r => Tdb.Read(File.ReadAllBytes(RosterPath(ws, r.Season)), "SPBT", "DPBT").Values)
                                .SelectMany(t => t.Records).Select(r => Convert.ToInt64(r["AUDI"]));
            CommentaryImport.Run(ws, idx06, use => ReadGameFile(disc06.Path, CommentaryImport.Nhl06Big, use), wanted, log);
        }
        else if (Directory.Exists(Path.Combine(Dir(ws), "commentary"))) Directory.Delete(Path.Combine(Dir(ws), "commentary"), recursive: true);
        // Shown by the launcher: how many of each season's players the announcer names.
        if (bank is not null)
        {
            var spoken = CommentaryImport.FinalBank(ws);
            CommentaryImport.WriteCoverage(ws,
                [(Rosters.Original, tdb04), .. rosters.Select(r => (r.Season, File.ReadAllBytes(RosterPath(ws, r.Season))))],
                spoken);
        }

        // Goalie masks: per season, matching the converted rosters (and NHL 2004's own).
        log?.Report(UiText.T("Torwartmasken aus NHL 2005/06/07 werden übernommen …", "Taking goalie masks from NHL 2005/06/07 …"));
        var seasons = new List<(string, byte[])> { (Rosters.Original, tdb04) };
        foreach (var (season, _) in rosters) seasons.Add((season, File.ReadAllBytes(RosterPath(ws, season))));
        File.WriteAllText(UpdateMonthPath(ws), LatestRosterUpdate04(inv) is { } u ? u.Detail.Split('|')[1] : "");
        int masks = MaskImport.Run(ws, maskSources, seasons, tdb04, log);
        maskSources.Clear();

        // 3D faces: per season, for players without a head in NHL 2004 (the game closest to the season first).
        log?.Report(UiText.T("3D-Gesichter aus NHL 2005/06/07 werden übernommen …", "Taking 3D faces from NHL 2005/06/07 …"));
        int faces3d = FaceImport.Run(ws, faceSources,
            seasons.Select(x => (x.Item1, x.Item2, x.Item1 switch
            {
                Rosters.Nhl07 => new[] { "NHL 07", "NHL 06", "NHL 2005" },
                Rosters.Nhl06 => ["NHL 06", "NHL 07", "NHL 2005"],
                _ => ["NHL 2005", "NHL 06", "NHL 07"],
            })).ToList(), log);
        faceSources.Clear();

        // Player pictures of the match (goal scorer ...): NHL 2004 shows a silhouette for players it has none for.
        log?.Report(UiText.T("Spielerbilder für das Spiel werden ergänzt …", "Adding in-match player pictures …"));
        int pictures = PortraitImport.Run(ws.BaseDir, output, pictureSources,
            seasons.Select(x => (x.Item1, x.Item2, x.Item1 == Rosters.Nhl07 ? new[] { "NHL 07", "NHL 06", "NHL 2005" }
                                                  : x.Item1 == Rosters.Nhl06 ? ["NHL 06", "NHL 07", "NHL 2005"] : ["NHL 2005", "NHL 06", "NHL 07"])).ToList(), log);
        pictureSources.Clear();

        // Team logos of the season (Anaheim's new one of 2006, from NHL 07).
        var logos = LogoImport.Run(ws, inv.Get(SourceKind.Nhl07Disc) is { } d07disc ? GameFile(d07disc.Path, "fe/tlogoapt.viv") : null,
            converted.Keys, log);

        // HD ice from NHL 06/07's ice textures (after the logos: the season's arena.viv is built on theirs).
        IceImport.Run(ws, inv.Get(SourceKind.Nhl06Disc) is { } ice06 ? GameFile(ice06.Path, "gamedata/IceTxtrs.big") : null,
            inv.Get(SourceKind.Nhl07Disc) is { } ice07 ? GameFile(ice07.Path, "gamedata/IceTxtrs.big") : null, converted.Keys, log,
            inv.Get(SourceKind.Nhl05Disc1) is { } ice05 ? GameFile(ice05.Path, "gamedata/IceTxtrs.big") : null);

        // Jerseys: NHL 06's picks, then NHL 07's new designs (without NHL 06: its picks as NHL 07 has them).
        var jerseySources = new List<JerseyImport.Source>();
        var nhl06 = inv.Get(SourceKind.Nhl06Disc);
        if (nhl06 is not null) jerseySources.Add(new(nhl06.Path, "NHL 06", "nhl2006PC.tdb", JerseyImport.Picks06));
        if (inv.Get(SourceKind.Nhl07Disc) is { } nhl07)
        {
            var picks = new Dictionary<string, int[]>(JerseyImport.Picks07, StringComparer.Ordinal);
            if (nhl06 is null)
                foreach (var (team, vs) in JerseyImport.Picks06From07)
                    picks[team] = [.. vs, .. picks.GetValueOrDefault(team, [])];
            jerseySources.Add(new(nhl07.Path, "NHL 07", "nhl2007PC.tdb", picks));
        }
        // NHL 2005 last (the variants taken before keep their numbers): jerseys on disc 1, database on disc 2
        if (inv.Get(SourceKind.Nhl05Disc1) is { } nhl05a && inv.Get(SourceKind.Nhl05Disc2) is { } nhl05b)
            jerseySources.Add(new(nhl05a.Path, "NHL 2005", "nhl2005PC.tdb", JerseyImport.Picks05, nhl05b.Path));
        int jerseys = 0;
        var counts = new Dictionary<string, int>();
        var origins = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (jerseySources.Count > 0)
        {
            log?.Report(UiText.T("Zusätzliche Trikots aus NHL 2005/06/07 werden übernommen …", "Taking extra jerseys from NHL 2005/06/07 …"));
            jerseys = JerseyImport.Run(ws, jerseySources, dbViv04, output, counts, origins, log);
        }
        File.WriteAllText(Path.Combine(Dir(ws), "jerseys.json"), JsonSerializer.Serialize(counts));

        // The German arena announcer of NHL 07 (more names) or NHL 06.
        {
            var deDisc = inv.Get(SourceKind.Nhl07Disc) ?? nhl06;
            // NHL 2005: index on disc 2, the German bank on disc 1
            var d05a = inv.Get(SourceKind.Nhl05Disc1);
            var d05b = inv.Get(SourceKind.Nhl05Disc2);
            RinkSpeechImport.Run(ws, deDisc is not null ? GameFile(deDisc.Path, RinkSpeechImport.Nhl06Idx) : null,
                deDisc is not null ? GameFile(deDisc.Path, RinkSpeechImport.Nhl06Big) : null, log,
                d05a is not null && d05b is not null ? GameFile(d05b.Path, RinkSpeechImport.Nhl06Idx) : null,
                d05a is not null && d05b is not null ? GameFile(d05a.Path, RinkSpeechImport.Nhl06Big) : null);
            // the English one (NHL 2004's voice) with the names of NHL 07 (4759) or NHL 06 (3237)
            RinkSpeechImport.RunEnglish07(ws, deDisc is not null ? GameFile(deDisc.Path, RinkSpeechImport.Nhl07EnIdx) : null,
                deDisc is not null ? GameFile(deDisc.Path, RinkSpeechImport.Nhl07EnBig) : null, log);
        }

        // Sticks and skates of NHL 07/06 (their jerseys.viv is built on the one above).
        EquipmentImport.Run(ws, nhl06 is not null ? GameFile(nhl06.Path, "gamedata/players.viv") : null,
            inv.Get(SourceKind.Nhl07Disc) is { } eq07 ? GameFile(eq07.Path, "gamedata/players.viv") : null, log);
        File.WriteAllText(Path.Combine(Dir(ws), "jersey-origins.json"), JsonSerializer.Serialize(origins));

        log?.Report(UiText.T("Menümusik aus NHL 05/06/07 wird übernommen …", "Taking menu music from NHL 05/06/07 …"));
        int songs = MusicImport.Run(ws, inv, log);

        // Score clocks of NHL 2005/06/07 for d3d8.dll (the launcher's choice under Advanced).
        log?.Report(UiText.T("Anzeigetafeln aus NHL 05/06/07 werden übernommen …", "Taking the score clocks of NHL 05/06/07 …"));
        int clocks = ScoreboardImport.Run(inv, output, log);

        var final = Path.Combine(Dir(ws), "game");
        if (Directory.Exists(final)) Directory.Delete(final, recursive: true);
        if (Directory.Exists(output)) Directory.Move(output, final);
        var hashes = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (Directory.Exists(final))
            foreach (var file in Directory.EnumerateFiles(final, "*", SearchOption.AllDirectories))
            {
                using var stream = File.OpenRead(file);
                hashes[Path.GetRelativePath(final, file)] = Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(stream));
            }
        File.WriteAllText(Path.Combine(Dir(ws), "hashes.json"), JsonSerializer.Serialize(hashes));
        File.WriteAllText(StampPath(ws), JsonSerializer.Serialize(new Stamp(Version, ids, portraits, jerseys)));
        log?.Report(UiText.T($"{portraits} zusätzliche Spielerfotos, {jerseys} zusätzliche Trikots, {pictures} Spielerbilder im Spiel, {masks} Torwartmasken, {faces3d} 3D-Gesichter, {logos} {(logos == 1 ? "neues Teamlogo" : "neue Teamlogos")}, {songs} Songs.", $"{portraits} extra player photos, {jerseys} extra jerseys, {pictures} in-match player pictures, {masks} goalie masks, {faces3d} 3D faces, {logos} new team {(logos == 1 ? "logo" : "logos")}, {songs} songs."));
        return portraits;
    }

    private static Stamp? ReadStamp(Install.Workspace ws)
    {
        try { return File.Exists(StampPath(ws)) ? JsonSerializer.Deserialize<Stamp>(File.ReadAllText(StampPath(ws))) : null; }
        catch (JsonException) { return null; }
    }

    private static string Identity(SourceFile f)
    {
        var info = new FileInfo(f.Path);
        return $"{f.Kind}|{info.Name}|{info.Length}|{info.LastWriteTimeUtc.Ticks}";
    }

    // ------------------------------------------------------------------ portraits (NHL 2005 disc 2, NHL 06)

    /// <summary>
    /// Photos from one successor disc for the NHL 2004 players in <paramref name="players04"/> whose
    /// picture number is not in <paramref name="have"/> yet. Both games keep their data in one zip
    /// in the root of the disc (NHL 2005 disc 2: COMPRESSED.ZIP, NHL 06/07: 0compressed.zip) with
    /// db\db.viv (nhl2005PC.tdb / nhl2006PC.tdb / nhl2007PC.tdb) and fe\portapt.viv.
    /// </summary>
    private static (int Known, int New, byte[] Tdb, byte[]? Stats, PortraitImport.Source Pictures) Portraits(string game, string isoPath, string output, HashSet<int> have, List<Player> players04,
                                                             Bgra32 background, IProgress<string>? log)
    {
        using var iso = IsoImage.Open(isoPath);
        using var zip = OpenGameZip(iso, isoPath, out var zipStream);
        using var zipOwner = zipStream;
        var dbViv = ReadZip(zip, @"db\db.viv");
        var tdbName = VivArchive.Parse(dbViv).Select(e => e.Name)
            .FirstOrDefault(n => System.Text.RegularExpressions.Regex.IsMatch(n, @"^nhl20\d\dPC\.tdb$", System.Text.RegularExpressions.RegexOptions.IgnoreCase))
            ?? throw new InvalidDataException($"{Path.GetFileName(isoPath)}: no PC roster database.");
        var tdb = TdbBytes(dbViv, tdbName);
        var players06 = Players(Tdb.Read(tdb, "SPBT"));
        var portApt = ReadZip(zip, @"fe\portapt.viv");
        var photos = VivArchive.Parse(portApt)
            .Where(e => e.Name.Length >= 4 && int.TryParse(e.Name.AsSpan(0, 4), out _))
            .ToDictionary(e => int.Parse(e.Name.AsSpan(0, 4)));

        // The successor's picture number for each name (first match with a photo).
        var byName = new Dictionary<(string, string), int>();
        foreach (var p in players06)
            if (photos.ContainsKey(p.Art)) byName.TryAdd((p.First, p.Last), p.Art);
        var pictures = new PortraitImport.Source(game, portApt, byName.ToDictionary(x => x.Key, x => photos[x.Value]));

        bool Save(string first, string last, int art, int sourceArt)
        {
            Bgra32 photo;
            try { photo = Photo06(portApt, photos[sourceArt]); }
            catch (InvalidDataException e)
            {
                log?.Report($"  {first} {last}: {e.Message}");
                return false;
            }
            var med = Frame(photo, background);
            var small = Picture.Resize(med, SmallW, SmallH);
            Write(output, FacesMed, art, Picture.SaveJpeg(med));
            Write(output, FacesSmall, art, Picture.SaveJpeg(small));
            have.Add(art);
            return true;
        }

        // NHL 2004's players: under NHL 2004's picture number.
        int count = 0;
        var names04 = new HashSet<(string, string)>();
        foreach (var p in players04)
        {
            names04.Add((p.First, p.Last));
            if (p.Art <= 0 || have.Contains(p.Art) || !byName.TryGetValue((p.First, p.Last), out var art06)) continue;
            if (Save(p.First, p.Last, p.Art, art06)) count++;
        }
        // Players new to NHL 2004 (for the successor's rosters): under the successor's picture number.
        int extra = 0;
        foreach (var p in players06)
            if (p.Art > 0 && !names04.Contains((p.First, p.Last)) && photos.ContainsKey(p.Art) && !have.Contains(p.Art)
                && Save(p.First, p.Last, p.Art, p.Art)) extra++;
        byte[]? stats = null;
        try { stats = TdbBytes(dbViv, StatsImport.StatsTdb); } catch (InvalidDataException) { }
        return (count, extra, tdb, stats, pictures);
    }

    private static void Write(string output, string folder, int art, byte[] jpeg)
    {
        var path = Path.Combine(output, folder, $"{art:D4}.jpg");
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllBytes(path, jpeg);
    }

    private sealed record Player(string First, string Last, int Art);

    private static List<Player> Players(Dictionary<string, TdbTable> db) =>
        [.. db["SPBT"].Records.Select(r => new Player(
            ((string)r["FNME"]).ToLowerInvariant(), ((string)r["LNME"]).ToLowerInvariant(), (int)(long)r["ART_"]))];

    public static byte[] TdbBytes(byte[] dbViv, string name)
    {
        var entry = VivArchive.Parse(dbViv).FirstOrDefault(e => e.Name.Equals(name, StringComparison.OrdinalIgnoreCase))
            ?? throw new InvalidDataException($"{name} not found in db.viv.");
        return RefPack.Unwrap(dbViv.AsSpan((int)entry.Offset, (int)entry.Size).ToArray());
    }

    /// <summary>The game data zip in the root of an NHL 2005 disc 2 or NHL 06 disc (the largest .zip there).</summary>
    public static ZipArchive OpenGameZip(IsoImage iso, string isoPath, out Stream zipStream)
    {
        var zipEntry = iso.Entries.Where(e => e.Path.Count(c => c == '/') == 1 && e.Path.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            .OrderByDescending(e => e.Size).FirstOrDefault()
            ?? throw new InvalidDataException($"{Path.GetFileName(isoPath)}: no game data zip on the disc.");
        zipStream = iso.OpenRead(zipEntry);
        return new ZipArchive(zipStream, ZipArchiveMode.Read);
    }

    /// <summary>Announcer names of a converted roster (CommentaryNames), with a line in the log.</summary>
    private static byte[] Commentary(CommentaryNames.Voices voices, byte[] roster, IProgress<string>? log)
    {
        var result = CommentaryNames.Apply(voices, roster, out int named, out int corrected);
        log?.Report(UiText.T($"  Kommentar: {named} Spieler über ihren Nachnamen benannt, {corrected} Verwechslungen behoben",
                             $"  Commentary: {named} players named by their surname, {corrected} mix-ups fixed"));
        return result;
    }

    /// <summary>gamedata/<paramref name="file"/> of NHL 06 (on the disc) or NHL 07 (in the game data zip); null if none.</summary>
    private static byte[]? GameDataViv(string isoPath, string file) => GameFile(isoPath, $"gamedata/{file}");

    /// <summary>A file of the game (path with '/'), from the disc or the game data zip on it.</summary>
    public static byte[]? GameFile(string isoPath, string path)
    {
        try
        {
            using var iso = IsoImage.Open(isoPath);
            if (iso.Find(path) is { } entry)
            {
                using var s = iso.OpenRead(entry);
                using var ms = new MemoryStream(checked((int)entry.Size));
                s.CopyTo(ms);
                return ms.ToArray();
            }
            using var zip = OpenGameZip(iso, isoPath, out var zipStream);
            using var owner = zipStream;
            var name = path.Replace('/', '\\');
            return zip.Entries.Any(e => e.FullName.Replace('/', '\\').Equals(name, StringComparison.OrdinalIgnoreCase))
                ? ReadZip(zip, name) : null;
        }
        catch (InvalidDataException) { return null; }
    }

    /// <summary>A file of a disc image (or of the game zip on it) as a stream for <paramref name="use"/>, read forward.</summary>
    private static void ReadGameFile(string isoPath, string path, Action<Stream> use)
    {
        using var iso = IsoImage.Open(isoPath);
        if (iso.Find(path.Replace('\\', '/')) is { } entry)
        {
            using var s = iso.OpenRead(entry);
            use(s);
            return;
        }
        using var zip = OpenGameZip(iso, isoPath, out var zipStream);
        using var owner = zipStream;
        var e = zip.Entries.FirstOrDefault(x => x.FullName.Replace('/', '\\').Equals(path, StringComparison.OrdinalIgnoreCase))
            ?? throw new InvalidDataException($"'{path}' not found in the game data zip.");
        using var z = e.Open();
        use(z);
    }

    internal static byte[] ReadZip(ZipArchive zip, string name)
    {
        var entry = zip.Entries.FirstOrDefault(e => e.FullName.Replace('/', '\\').Equals(name, StringComparison.OrdinalIgnoreCase))
            ?? throw new InvalidDataException($"'{name}' not found in the game data zip.");
        using var s = entry.Open();
        using var ms = new MemoryStream((int)entry.Length);
        s.CopyTo(ms);
        return ms.ToArray();
    }

    /// <summary>NNNN.big in portapt.viv: a RefPack-packed archive with NNNN.fsh, one 64×128 BGRA picture.</summary>
    private static Bgra32 Photo06(byte[] portApt, VivEntry entry)
    {
        var big = RefPack.Unwrap(portApt.AsSpan((int)entry.Offset, (int)entry.Size).ToArray());
        var fshEntry = VivArchive.Parse(big).FirstOrDefault(e => e.Name.EndsWith(".fsh", StringComparison.OrdinalIgnoreCase))
            ?? throw new InvalidDataException($"{entry.Name}: no picture inside.");
        var fsh = RefPack.Unwrap(big.AsSpan((int)fshEntry.Offset, (int)fshEntry.Size).ToArray());
        var images = Fsh.Entries(fsh);
        if (images.Count == 0) throw new InvalidDataException($"{entry.Name}: empty picture bank.");
        return Fsh.Decode(fsh, images[0]);
    }

    private static HashSet<int> ExistingPortraits(Install.Workspace ws)
    {
        var dir = Path.Combine(ws.BaseDir, FacesMed);
        return [.. Directory.EnumerateFiles(dir, "*.jpg")
            .Select(f => Path.GetFileNameWithoutExtension(f))
            .Where(n => n.Length == 4 && int.TryParse(n, out _))
            .Select(int.Parse)];
    }

    /// <summary>
    /// The studio background of NHL 2004's photos: for each pixel the median of the light grey
    /// values the photos show there (where at least a quarter of them show background). The middle,
    /// always covered by a face, is filled row by row from both sides. Black 1-pixel border.
    /// </summary>
    private static Bgra32 Background(Install.Workspace ws)
    {
        var hist = new int[MedW * MedH * 256];
        int photos = 0;
        foreach (var file in Directory.EnumerateFiles(Path.Combine(ws.BaseDir, FacesMed), "*.jpg"))
        {
            Bgra32 img;
            try { img = Picture.Load(File.ReadAllBytes(file)); }
            catch (Exception e) when (e is NotSupportedException or FileFormatException or IOException) { continue; }
            if (img.Width != MedW || img.Height != MedH) continue;
            photos++;
            for (int i = 0; i < MedW * MedH; i++)
            {
                int b = img.Pixels[i * 4], g = img.Pixels[i * 4 + 1], r = img.Pixels[i * 4 + 2];
                int max = Math.Max(r, Math.Max(g, b)), min = Math.Min(r, Math.Min(g, b));
                int lum = (r + g + b) / 3;
                if (max - min < 12 && lum > 105) hist[i * 256 + lum]++;
            }
        }
        var grey = new double[MedW * MedH];
        for (int i = 0; i < grey.Length; i++)
        {
            int n = 0;
            for (int v = 0; v < 256; v++) n += hist[i * 256 + v];
            grey[i] = double.NaN;
            if (n < Math.Max(1, photos / 4)) continue;
            int half = n / 2, run = 0;
            for (int v = 0; v < 256; v++)
                if ((run += hist[i * 256 + v]) > half) { grey[i] = v; break; }
        }
        var px = new byte[MedW * MedH * 4];
        for (int y = 0; y < MedH; y++)
        {
            var known = Enumerable.Range(0, MedW).Where(x => !double.IsNaN(grey[y * MedW + x])).ToList();
            for (int x = 0; x < MedW; x++)
            {
                double v = grey[y * MedW + x];
                if (double.IsNaN(v))
                {
                    if (known.Count == 0) v = 190;
                    else
                    {
                        int left = known.LastOrDefault(k => k < x, -1), right = known.FirstOrDefault(k => k > x, -1);
                        v = left < 0 ? grey[y * MedW + right] : right < 0 ? grey[y * MedW + left]
                            : grey[y * MedW + left] + (grey[y * MedW + right] - grey[y * MedW + left]) * (x - left) / (right - left);
                    }
                }
                bool border = x == 0 || y == 0 || x == MedW - 1 || y == MedH - 1;
                byte c = border ? (byte)0 : (byte)Math.Round(v);
                int q = (y * MedW + x) * 4;
                px[q] = px[q + 1] = px[q + 2] = c;
                px[q + 3] = 255;
            }
        }
        return new Bgra32(MedW, MedH, px);
    }

    /// <summary>
    /// NHL 06's photo framed like NHL 2004's: NHL 06 shows more space around the head, so the photo
    /// is enlarged by 15 % (and narrowed by 7 %, NHL 06's pictures are stretched wider), shifted up
    /// 11 pixels and laid over the background inside the border.
    /// </summary>
    private static Bgra32 Frame(Bgra32 photo, Bgra32 background)
    {
        const int w = 92, h = 140, dx = -2, dy = -11;
        var scaled = Picture.Resize(photo, w, h);
        var px = (byte[])background.Pixels.Clone();
        for (int y = 1; y < MedH - 1; y++)
            for (int x = 1; x < MedW - 1; x++)
            {
                int sx = x - dx, sy = y - dy;
                if (sx < 0 || sy < 0 || sx >= w || sy >= h) continue;
                int s = (sy * w + sx) * 4, d = (y * MedW + x) * 4;
                int a = scaled.Pixels[s + 3];
                for (int c = 0; c < 3; c++) px[d + c] = (byte)((scaled.Pixels[s + c] * a + px[d + c] * (255 - a) + 127) / 255);
            }
        return new Bgra32(MedW, MedH, px);
    }
}
