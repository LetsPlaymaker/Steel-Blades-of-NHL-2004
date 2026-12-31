using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using SteelBlades.Core.Archives;
using SteelBlades.Core.Data;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// The player's own roster files in DISCS, e.g. a community roster such as "NHL04 Rebuilt": a db.viv in
/// a folder of its own (DISCS\NHL04 Rebuilt 2015-16\db.viv; the menu shows the folder's name) or any .viv
/// directly in DISCS (the menu shows the file's name). The roster season picked in the launcher is the
/// only one: such a file replaces the roster completely, nothing is mixed in.
///
/// Taken from the file are only its databases (the .tdb entries NHL 2004's db.viv has too: players,
/// teams, rosters, schedules, statistics). The text files next to them (tweaksDefaults.txt, tune*.txt,
/// gm*.txt) are tuning and stay NHL 2004's; tuning.viv, saved games (.exh) and tournaments (.tou) are not
/// read. Team abbreviations, logos, jerseys, the announcer and the game year stay as they are.
///
/// Faces and photos: a community roster numbers its players' pictures (ART_) for its own face packs, so
/// NHL 2004's picture under the same number is often another player. Every player gets the picture
/// number Steel Blades has for him by name (the newest converted season of NHL 2005/06/07 first, then
/// NHL 2004's own players), so the 3D head, mask and photo show him; a player without one gets a number
/// with no picture: the game's default head and no photo.
///
/// Exhibition roster: community rosters keep their lineups in "NHL 2004 Exh.exh" (NHL04 Rebuilt: the db.viv
/// alone has Crosby without a team). An .exh next to the roster file is taken along (<see cref="Exhibition"/>):
/// its rosters, with the settings of the player's own game.
///
/// The conversion is kept in legacy\own-rosters and redone when the file or the pictures change.
/// </summary>
public static class UserRosters
{
    /// <summary>Raise when the output changes.</summary>
    private const int Version = 5;

    public const string IdPrefix = "own-";
    private const long MaxFileSize = 64L << 20;

    private static readonly string[] PlayerTables = ["SPBT", "DPBT"];

    public sealed record Entry(string Id, string Label, string Source, long Length, long Modified, string MapKey, int Version,
                               string? LooksSeason, int Players, int Matched, Dictionary<string, string> Tdbs, string? ExhSha = null, long ExhModified = 0);

    /// <summary>The exhibition roster file next to a roster file (and the name the game gives it in My Documents\NHL 2004\DB).</summary>
    public const string ExhFile = "NHL 2004 Exh.exh";

    private static string Dir(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "own-rosters");
    private static string IndexPath(Install.Workspace ws) => Path.Combine(Dir(ws), "index.json");
    private static string TdbPath(Install.Workspace ws, string id, string name) => Path.Combine(Dir(ws), id, name);

    public static bool IsOwn(string roster) => roster.StartsWith(IdPrefix, StringComparison.Ordinal);

    /// <summary>The converted own rosters, in the order of the menu.</summary>
    public static List<Entry> Entries(Install.Workspace ws)
    {
        try
        {
            if (!File.Exists(IndexPath(ws))) return [];
            var list = JsonSerializer.Deserialize<List<Entry>>(File.ReadAllText(IndexPath(ws))) ?? [];
            return [.. list.Where(e => e.Tdbs.Keys.All(n => File.Exists(TdbPath(ws, e.Id, n))))];
        }
        catch (Exception e) when (e is JsonException or IOException or UnauthorizedAccessException) { return []; }
    }

    public static Entry? Get(Install.Workspace ws, string id) => Entries(ws).FirstOrDefault(e => e.Id == id);

    /// <summary>The name shown in the menu, or the id.</summary>
    public static string Label(Install.Workspace ws, string id) => Get(ws, id)?.Label ?? id;

    /// <summary>
    /// The season whose 3D heads and masks the profile takes for an own roster (its picture numbers were
    /// matched to that season), or NHL 2004's own.
    /// </summary>
    public static string LooksSeason(Install.Workspace ws, string id) => Get(ws, id)?.LooksSeason ?? LegacyImport.Rosters.Original;

    /// <summary>NHL 2004's db.viv with the databases of the own roster.</summary>
    public static byte[] Apply(Install.Workspace ws, string id, byte[] dbViv)
    {
        var entry = Get(ws, id) ?? throw new InvalidDataException($"Own roster '{id}' not found.");
        foreach (var name in entry.Tdbs.Keys)
            dbViv = JerseyImport.ReplaceEntry(dbViv, name, File.ReadAllBytes(TdbPath(ws, id, name)));
        return dbViv;
    }

    // ------------------------------------------------------------------ finding

    private sealed record Candidate(string Label, string Path);

    /// <summary>Roster files in DISCS: .viv files in it and in its folders (one level) with NHL 2004's databases.</summary>
    private static List<Candidate> Find(string sourceFolder)
    {
        var found = new List<Candidate>();
        if (!Directory.Exists(sourceFolder)) return found;
        foreach (var file in Directory.EnumerateFiles(sourceFolder, "*.viv").Order(StringComparer.OrdinalIgnoreCase))
            if (LooksLikeRoster(file)) found.Add(new(Path.GetFileName(file), file));
        foreach (var dir in Directory.EnumerateDirectories(sourceFolder).Order(StringComparer.OrdinalIgnoreCase))
        {
            List<string> files;
            try { files = [.. Directory.EnumerateFiles(dir, "*.viv").Order(StringComparer.OrdinalIgnoreCase).Where(LooksLikeRoster)]; }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { continue; }
            var folder = Path.GetFileName(dir);
            foreach (var file in files)
                found.Add(new(files.Count == 1 ? folder : $"{folder} / {Path.GetFileName(file)}", file));
        }
        return found;
    }

    /// <summary>A BIGF archive with NHL 2004's player database (not NHL 2005's update, which has nhl2005PC.tdb).</summary>
    private static bool LooksLikeRoster(string path)
    {
        try
        {
            var info = new FileInfo(path);
            if (info.Length is < 16 or > MaxFileSize) return false;
            var names = VivArchive.Parse(File.ReadAllBytes(path)).Select(e => e.Name).ToList();
            return names.Contains("nhl2004PC.tdb", StringComparer.OrdinalIgnoreCase) && names.Contains("nhlrost.tdb", StringComparer.OrdinalIgnoreCase);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException or OverflowException) { return false; }
    }

    private static string Slug(string label)
    {
        var sb = new StringBuilder();
        foreach (var c in label.ToLowerInvariant())
            if (c is >= 'a' and <= 'z' or >= '0' and <= '9') sb.Append(c);
            else if (sb.Length > 0 && sb[^1] != '-') sb.Append('-');
        var slug = sb.ToString().Trim('-');
        if (slug.Length > 40) slug = slug[..40].TrimEnd('-');
        return slug.Length == 0 ? "roster" : slug;
    }

    // ------------------------------------------------------------------ refresh

    /// <summary>
    /// Brings legacy\own-rosters up to date with the roster files in <paramref name="sourceFolder"/>: new or
    /// changed files are converted, removed ones dropped. Cheap when nothing changed (no database is read).
    /// Returns a line per file that could not be used.
    /// </summary>
    public static List<string> Refresh(Install.Workspace ws, string sourceFolder, IProgress<string>? log = null)
    {
        var problems = new List<string>();
        if (!ws.HasBase) return problems;
        var candidates = Find(sourceFolder);
        var old = Entries(ws);
        if (candidates.Count == 0 && old.Count == 0) return problems;
        var (mapKey, looks) = Pictures(ws);
        var result = new List<Entry>();
        var ids = new HashSet<string>(StringComparer.Ordinal);
        Looks? pictures = null;
        foreach (var c in candidates)
        {
            var info = new FileInfo(c.Path);
            var id = IdPrefix + Slug(c.Label);
            for (int n = 2; !ids.Add(id); n++) id = $"{IdPrefix}{Slug(c.Label)}-{n}";
            var have = old.FirstOrDefault(e => e.Id == id);
            var exhSource = Path.Combine(Path.GetDirectoryName(c.Path)!, ExhFile);
            long exhModified = File.Exists(exhSource) ? File.GetLastWriteTimeUtc(exhSource).Ticks : 0;
            if (have is not null && have.Source == c.Path && have.Length == info.Length && have.Modified == info.LastWriteTimeUtc.Ticks
                && have.MapKey == mapKey && have.Version == Version && have.ExhModified == exhModified)
            {
                result.Add(have with { Label = c.Label });
                continue;
            }
            try
            {
                log?.Report(UiText.T($"Eigener Kader „{c.Label}“ wird übernommen …", $"Taking the own roster \"{c.Label}\" …"));
                pictures ??= Looks.Load(ws, looks);
                var (tdbs, players, matched) = ConvertFile(ws, File.ReadAllBytes(c.Path), pictures);
                var dir = Path.Combine(Dir(ws), id);
                if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true);
                Directory.CreateDirectory(dir);
                var hashes = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                foreach (var (name, bytes) in tdbs)
                {
                    File.WriteAllBytes(TdbPath(ws, id, name), bytes);
                    hashes[name] = Convert.ToHexStringLower(SHA256.HashData(bytes));
                }
                string? exhSha = null;
                if (exhModified != 0)
                {
                    var exh = File.ReadAllBytes(exhSource);
                    if (Exhibition.Chunks(exh) is null)
                        problems.Add(UiText.T($"Eigener Kader „{c.Label}“: {ExhFile} ist kein Exhibition-Kader von NHL 2004 und wird nicht verwendet.",
                                              $"Own roster \"{c.Label}\": {ExhFile} is not an NHL 2004 exhibition roster and is not used."));
                    else
                    {
                        File.WriteAllBytes(Path.Combine(dir, ExhFile), exh);
                        exhSha = Convert.ToHexStringLower(SHA256.HashData(exh));
                    }
                }
                result.Add(new(id, c.Label, c.Path, info.Length, info.LastWriteTimeUtc.Ticks, mapKey, Version, looks, players, matched, hashes,
                               exhSha, exhModified));
                log?.Report(UiText.T($"  {players} Spieler, {matched} mit Gesicht/Foto aus Steel Blades, die übrigen mit Standardgesicht",
                                     $"  {players} players, {matched} with a face/photo from Steel Blades, the others with the default face")
                            + (exhSha is null ? "" : UiText.T("; Aufstellungen aus der .exh", "; lineups from the .exh")));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException
                                          or ArgumentException or IndexOutOfRangeException or OverflowException)
            {
                problems.Add(UiText.T($"Eigener Kader „{c.Label}“ nicht verwendbar: {e.Message}", $"Own roster \"{c.Label}\" cannot be used: {e.Message}"));
            }
        }
        foreach (var gone in old.Where(o => !result.Any(r => r.Id == o.Id)))
        {
            var dir = Path.Combine(Dir(ws), gone.Id);
            try { if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
        Directory.CreateDirectory(Dir(ws));
        File.WriteAllText(IndexPath(ws), JsonSerializer.Serialize(result, new JsonSerializerOptions { WriteIndented = true }));
        return problems;
    }

    // ------------------------------------------------------------------ exhibition roster

    /// <summary>
    /// Puts the own roster's exhibition roster into the saves folder the game uses (<paramref name="savesDir"/>), once:
    /// a later roster change of the player stays. Its settings (OPTS, RULE, TWKS: rules and AI sliders; UNLO:
    /// unlocks) are the player's own, taken from an .exh the game made (this folder's, else the profile's
    /// folder for NHL 2004's rosters, else the newest one); without any, after the first start. Run after
    /// <see cref="Install.ExhibitionRoster.Refresh"/>.
    /// </summary>
    public static void PrepareExhibition(Install.Workspace ws, Install.GameProfile profile, string savesDir, IProgress<string>? log = null)
    {
        var roster = LegacyImport.SelectedRoster(ws);
        if (!IsOwn(roster) || Get(ws, roster) is not { ExhSha: { } sha } entry) return;
        var source = Path.Combine(Dir(ws), entry.Id, ExhFile);
        var db = Path.Combine(savesDir, "NHL 2004", "DB");
        var target = Path.Combine(db, ExhFile);
        var marker = Path.Combine(db, "steelblades-own-exh.txt");
        try
        {
            if (File.Exists(target) && File.Exists(marker) && File.ReadAllText(marker).Trim() == sha) return;
            var reference = new[] { target, Path.Combine(ws.SavesDir(profile), "NHL 2004", "DB", ExhFile) }
                .Concat(Directory.Exists(Path.Combine(ws.Root, "saves"))
                    ? Directory.EnumerateFiles(Path.Combine(ws.Root, "saves"), ExhFile, SearchOption.AllDirectories).OrderByDescending(File.GetLastWriteTimeUtc)
                    : [])
                .Where(File.Exists).Select(File.ReadAllBytes).FirstOrDefault(b => Exhibition.Chunks(b) is not null);
            if (reference is null)
            {
                log?.Report(UiText.T("Aufstellungen des eigenen Kaders: kommen nach dem ersten Spielstart dazu.",
                                     "Lineups of the own roster: added after the first start of the game."));
                return;
            }
            var merged = Exhibition.WithSettings(File.ReadAllBytes(source), reference);
            Directory.CreateDirectory(db);
            if (File.Exists(target)) File.Move(target, $"{target}.bak-{DateTime.Now:yyyyMMdd-HHmmss}");
            File.WriteAllBytes(target, merged);
            File.WriteAllText(marker, sha);
            log?.Report(UiText.T($"Aufstellungen von „{entry.Label}“ übernommen (Einstellungen bleiben deine).",
                                 $"Lineups of \"{entry.Label}\" taken (the settings stay yours)."));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            log?.Report(UiText.T($"Aufstellungen des eigenen Kaders nicht übernommen: {e.Message}", $"Lineups of the own roster not taken: {e.Message}"));
        }
    }

    /// <summary>
    /// NHL 2004's exhibition roster file (.exh): a checksum (the byte sum of the rest of the file), a directory of
    /// 16-byte entries (name, the bytes 01 42 44 00, offset, size; entries past the end of the file are the game's own),
    /// then the tables (offsets count from 8 bytes before the end of the directory).
    /// </summary>
    private static class Exhibition
    {
        private static readonly string[] Settings = ["OPTS", "RULE", "TWKS", "UNLO"];

        public static List<(string Name, int Start, int Size)>? Chunks(byte[] d)
        {
            if (d.Length < 0x200 || d.Length > (4 << 20)) return null;
            var list = new List<(string, int, int)>();
            int o = 4;
            while (o + 16 <= d.Length && d[o + 4] == 1 && d[o + 5] == (byte)'B' && d[o + 6] == (byte)'D' && d[o + 7] == 0)
            {
                uint off = BitConverter.ToUInt32(d, o + 8), size = BitConverter.ToUInt32(d, o + 12);
                list.Add((Encoding.Latin1.GetString(d, o, 4), (int)Math.Min(off, int.MaxValue), (int)Math.Min(size, int.MaxValue)));
                o += 16;
            }
            if (list.Count == 0 || !list.Any(c => c.Item1 == "ROST")) return null;
            int tables = o - 8;
            var inFile = list.Where(c => (long)tables + c.Item2 + c.Item3 <= d.Length).Select(c => (c.Item1, tables + c.Item2, c.Item3)).ToList();
            if (Settings.Any(s => !inFile.Any(c => c.Item1 == s))) return null;
            return Sum(d) == BitConverter.ToUInt32(d, 0) ? inFile : null;
        }

        private static uint Sum(byte[] d)
        {
            uint sum = 0;
            for (int i = 4; i < d.Length; i++) sum += d[i];
            return sum;
        }

        /// <summary><paramref name="rosters"/> with the settings tables of <paramref name="settings"/> (same layout), checksum set.</summary>
        public static byte[] WithSettings(byte[] rosters, byte[] settings)
        {
            var a = Chunks(rosters) ?? throw new InvalidDataException("not an exhibition roster");
            var b = Chunks(settings) ?? throw new InvalidDataException("not an exhibition roster");
            var result = (byte[])rosters.Clone();
            foreach (var name in Settings)
            {
                var x = a.First(c => c.Name == name);
                var y = b.First(c => c.Name == name);
                if (x.Start != y.Start || x.Size != y.Size) throw new InvalidDataException($"{name}: other layout");
                Array.Copy(settings, y.Start, result, x.Start, x.Size);
            }
            BitConverter.TryWriteBytes(result.AsSpan(0, 4), Sum(result));
            return result;
        }
    }

    // ------------------------------------------------------------------ conversion

    /// <summary>
    /// The databases of a roster file, checked against NHL 2004's, with the picture numbers of Steel Blades.
    /// Only entries NHL 2004's db.viv has too, and only .tdb files.
    /// </summary>
    private static (Dictionary<string, byte[]> Tdbs, int Players, int Matched) ConvertFile(Install.Workspace ws, byte[] userViv, Looks pictures)
    {
        var baseViv = File.ReadAllBytes(Path.Combine(ws.BaseDir, JerseyImport.DbViv));
        var baseNames = VivArchive.Parse(baseViv).Select(e => e.Name).Where(n => n.EndsWith(".tdb", StringComparison.OrdinalIgnoreCase))
            .ToHashSet(StringComparer.OrdinalIgnoreCase);
        var userEntries = VivArchive.Parse(userViv);
        var jerseys = LegacyImport.JerseyCountsOf(ws);
        var tdbs = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        int players = 0, matched = 0;
        foreach (var e in userEntries.Where(e => baseNames.Contains(e.Name)))
        {
            var bytes = RefPack.Unwrap(userViv.AsSpan((int)e.Offset, (int)e.Size).ToArray());
            var user = TdbFile.Parse(bytes);
            var original = TdbFile.Parse(LegacyImport.TdbBytes(baseViv, e.Name));
            foreach (var t in original.Tables)
            {
                if (!user.Contains(t.Name)) throw new InvalidDataException($"{e.Name}: table {t.Name} missing.");
                var missing = t.Fields.Select(f => f.Name).Except(user[t.Name].Fields.Select(f => f.Name)).ToList();
                if (missing.Count > 0) throw new InvalidDataException($"{e.Name}: table {t.Name} lacks {string.Join(", ", missing)}.");
            }
            // The teams are NHL 2004's slots: logos, arenas and jerseys follow them by position.
            if (original.Contains("STEA") && user["STEA"].Records.Count != original["STEA"].Records.Count)
                throw new InvalidDataException($"{e.Name}: {user["STEA"].Records.Count} teams, NHL 2004 has {original["STEA"].Records.Count}.");
            bool pc = !e.Name.Equals("nhl2004.tdb", StringComparison.OrdinalIgnoreCase);
            bool teams = pc && original.Contains("STEA") && KeepTeamLooks(user["STEA"], original["STEA"], jerseys);
            // nhl2004.tdb is the consoles' copy of the database: kept as the file has it.
            foreach (var name in PlayerTables.Where(n => pc && user.Contains(n)))
            {
                var (n, m) = pictures.Apply(user[name]);
                // The players of the PC game (nhl2004.tdb is the consoles' copy).
                if (name == "SPBT" && e.Name.Equals("nhl2004PC.tdb", StringComparison.OrdinalIgnoreCase)) (players, matched) = (n, m);
            }
            var result = pc && (teams || PlayerTables.Any(user.Contains)) ? user.ToBytes() : bytes;
            if (!result.AsSpan().SequenceEqual(LegacyImport.TdbBytes(baseViv, e.Name))) tdbs[e.Name] = result;
        }
        if (!userEntries.Any(e => e.Name.Equals("nhl2004PC.tdb", StringComparison.OrdinalIgnoreCase))) throw new InvalidDataException("nhl2004PC.tdb missing.");
        if (tdbs.Count == 0) throw new InvalidDataException(UiText.T("die Datenbanken sind dieselben wie in NHL 2004.", "its databases are NHL 2004's own."));
        return (tdbs, players, matched);
    }

    /// <summary>
    /// Logos and jerseys stay Steel Blades': a team slot keeps NHL 2004's picture number (STEA.ART_, logos and
    /// uniform files) and the number of jerseys this installation has for it (STEA.JRSY; a roster made for
    /// other jersey packs names more, and a match with a jersey that is not there never finishes loading).
    /// Names and abbreviations are the file's. Returns true when something changed.
    /// </summary>
    private static bool KeepTeamLooks(TdbFile.Table user, TdbFile.Table original, IReadOnlyDictionary<string, int> jerseys)
    {
        bool changed = false;
        for (int r = 0; r < user.Records.Count; r++)
        {
            var o = original.Records[r];
            long art = original.Number(o, "ART_");
            long count = jerseys.TryGetValue(original.Text(o, "ABBR"), out var n) ? n : original.Number(o, "JRSY");
            if (user.Number(user.Records[r], "ART_") == art && user.Number(user.Records[r], "JRSY") == count) continue;
            var row = user.Fields.ToDictionary(f => f.Name, f => user.Get(user.Records[r], f));
            row["ART_"] = art;
            row["JRSY"] = count;
            user.Records[r] = user.Make(row);
            changed = true;
        }
        return changed;
    }

    /// <summary>
    /// What the picture numbers are matched against: the newest converted season (its heads and masks are
    /// then the profile's), else NHL 2004's own. The key changes when the import is redone.
    /// </summary>
    private static (string Key, string? Season) Pictures(Install.Workspace ws)
    {
        var season = LegacyImport.AvailableRosters(ws).LastOrDefault(r => r != LegacyImport.Rosters.Original && !IsOwn(r));
        var parts = new List<string> { Version.ToString(System.Globalization.CultureInfo.InvariantCulture), season ?? "-" };
        if (season is not null && File.Exists(LegacyImport.RosterFile(ws, season)))
            parts.Add(File.GetLastWriteTimeUtc(LegacyImport.RosterFile(ws, season)).Ticks.ToString(System.Globalization.CultureInfo.InvariantCulture));
        var hashes = Path.Combine(LegacyImport.Dir(ws), "hashes.json");
        if (File.Exists(hashes)) parts.Add(File.GetLastWriteTimeUtc(hashes).Ticks.ToString(System.Globalization.CultureInfo.InvariantCulture));
        return (string.Join("|", parts), season);
    }

    /// <summary>Picture numbers by player name, and which numbers have a photo.</summary>
    private sealed class Looks
    {
        private readonly Dictionary<string, int?> _byName = new(StringComparer.Ordinal);
        private readonly Dictionary<string, int?> _byInitial = new(StringComparer.Ordinal);
        private readonly HashSet<int> _photos = [];
        private readonly HashSet<int> _used = [];

        private static string Key(string first, string last) => $"{first.Trim().ToLowerInvariant()}|{last.Trim().ToLowerInvariant()}";

        private static string InitialKey(string first, string last) =>
            $"{(first.Trim().Length > 0 ? char.ToLowerInvariant(first.Trim()[0]) : ' ')}|{last.Trim().ToLowerInvariant()}";

        public static Looks Load(Install.Workspace ws, string? season)
        {
            var looks = new Looks();
            var baseViv = File.ReadAllBytes(Path.Combine(ws.BaseDir, JerseyImport.DbViv));
            var own = new List<(string First, string Last, int Art)>();
            if (season is not null && File.Exists(LegacyImport.RosterFile(ws, season)))
                own.AddRange(Players(File.ReadAllBytes(LegacyImport.RosterFile(ws, season))));
            var seasonArts = own.GroupBy(p => p.Art).ToDictionary(g => g.Key, g => g.Select(p => Key(p.First, p.Last)).ToHashSet());
            // NHL 2004's players under numbers the season does not give to someone else.
            var original = new List<(string First, string Last, int Art)>();
            foreach (var name in new[] { "nhl2004PC.tdb", "nhlrost.tdb" })
                original.AddRange(Players(LegacyImport.TdbBytes(baseViv, name)));
            foreach (var p in original)
                if (!seasonArts.TryGetValue(p.Art, out var names) || names.Contains(Key(p.First, p.Last))) own.Add(p);
            foreach (var p in own)
            {
                looks._used.Add(p.Art);
                Add(looks._byName, Key(p.First, p.Last), p.Art);
                Add(looks._byInitial, InitialKey(p.First, p.Last), p.Art);
            }
            looks._photos.UnionWith(Photos(Path.Combine(ws.BaseDir, LegacyImport.FacesMed)));
            looks._photos.UnionWith(Photos(Path.Combine(LegacyImport.Dir(ws), "game", LegacyImport.FacesMed)));
            looks._used.UnionWith(looks._photos);
            return looks;
        }

        // A name with two different numbers (two players of that name) is not matched.
        private static void Add(Dictionary<string, int?> map, string key, int art)
        {
            if (!map.TryGetValue(key, out var have)) map[key] = art;
            else if (have != art) map[key] = null;
        }

        private static IEnumerable<(string First, string Last, int Art)> Players(byte[] tdb) =>
            Tdb.Read(tdb, PlayerTables).Values.SelectMany(t => t.Records)
                .Select(r => ((string)r["FNME"], (string)r["LNME"], (int)(long)r["ART_"]));

        private static IEnumerable<int> Photos(string dir) =>
            Directory.Exists(dir)
                ? Directory.EnumerateFiles(dir, "*.jpg").Select(Path.GetFileNameWithoutExtension)
                    .Where(n => n!.Length == 4 && int.TryParse(n, out _)).Select(n => int.Parse(n!))
                : [];

        private int? Find(string first, string last)
        {
            if (_byName.TryGetValue(Key(first, last), out var art)) return art;
            return _byInitial.TryGetValue(InitialKey(first, last), out art) ? art : null;
        }

        /// <summary>Sets ART_ (and PORT where the table has it) of every player. Returns players and matched ones.</summary>
        public (int Players, int Matched) Apply(TdbFile.Table table)
        {
            if (!table.Has("ART_") || !table.Has("FNME") || !table.Has("LNME")) return (0, 0);
            // Without a picture: the highest number the field holds that no picture uses (the game's default head, no photo).
            int none = (int)Math.Min((1L << table.Field("ART_").BitLength) - 1, 16383);
            while (none > 0 && _used.Contains(none)) none--;
            int matched = 0;
            for (int r = 0; r < table.Records.Count; r++)
            {
                var rec = table.Records[r];
                var art = Find(table.Text(rec, "FNME"), table.Text(rec, "LNME"));
                if (art is not null) matched++;
                var row = table.Fields.ToDictionary(f => f.Name, f => table.Get(rec, f));
                row["ART_"] = (long)(art ?? none);
                if (table.Has("PORT")) row["PORT"] = art is { } a && _photos.Contains(a) ? 1L : 0L;
                table.Records[r] = table.Make(row);
            }
            return (table.Records.Count, matched);
        }
    }
}
