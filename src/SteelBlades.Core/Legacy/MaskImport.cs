using System.Security.Cryptography;
using System.Text.Json;
using SteelBlades.Core.Archives;
using SteelBlades.Core.Data;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// Goalie masks from NHL 2005 (disc 1), NHL 06 and NHL 07, per roster season.
///
/// NHL 2004 keeps them in gamedata\masks.viv: PMSKnnnn.fsh for a goalie with his own mask (nnnn = his
/// ART_ in SPBT, 70 goalies) and TMSKnnnn.fsh per team (nnnn = STEA.ART_). The game builds the name
/// PMSK%04d from the goalie's ART_ and takes TMSK%04d of his team when masks.viv has no such file
/// (nhl2004.exe 0x5A52E1), so new masks need nothing but new files. Each bank holds GMFT (the mask,
/// 256×256 DXT1) and GSK0 (pads, 256×128). NHL 06/07 have goalies.viv|goalies_helm_nnnn.fsh with GMFT in
/// the same layout (pads separately, in another layout): the new PMSK is the team's TMSK with the GMFT
/// pixels of NHL 06/07, so the pads keep the team colours.
///
/// A mask shows the goalie's team of that year. So each season gets its own masks.viv:
/// 2005/06 and 2006/07 take every mask of NHL 06 / NHL 07 (and drop NHL 2004's mask of a goalie who has
/// changed teams since); 2003/04 and 2004/05 only add masks for goalies without one whose team in
/// NHL 06 / 07 is still the same.
/// </summary>
public static class MaskImport
{
    public const string MasksViv = @"gamedata\masks.viv";
    private const int NhlTeams = 30;   // STEA.ART_ 0-29: the NHL clubs, in every game of the series

    public sealed record Source(string Season, string Game, byte[] Tdb, byte[] GoaliesViv);

    private sealed record Goalie(int Art, string Team, int TeamArt);

    private static string Dir(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "masks");
    private static string SeasonFile(Install.Workspace ws, string season) => Path.Combine(Dir(ws), $"{season}.viv");
    private static string ListPath(Install.Workspace ws) => Path.Combine(Dir(ws), "masks.json");

    /// <summary>masks.viv of the picked season, if it has new masks.</summary>
    public static Install.OverlayFile? Overlay(Install.Workspace ws, string season)
    {
        Dictionary<string, string>? list;
        try { list = File.Exists(ListPath(ws)) ? JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(ListPath(ws))) : null; }
        catch (JsonException) { return null; }
        if (list is null || !list.TryGetValue(season, out var sha) || !File.Exists(SeasonFile(ws, season))) return null;
        return Install.OverlayFile.FromFile(MasksViv, SeasonFile(ws, season), sha, $"legacy:masks {season}");
    }

    /// <summary>
    /// Writes a masks.viv per season of <paramref name="seasons"/> (season → roster database in NHL 2004's
    /// format). Returns the number of masks added, over all seasons.
    /// </summary>
    public static int Run(Install.Workspace ws, IReadOnlyList<Source> sources, IReadOnlyList<(string Season, byte[] Tdb)> seasons,
                          byte[] tdb04, IProgress<string>? log)
    {
        var dir = Dir(ws);
        if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true);
        if (sources.Count == 0) return 0;
        Directory.CreateDirectory(dir);

        using var base04 = VivArchive.Open(Path.Combine(ws.BaseDir, MasksViv));
        var names04 = base04.Entries.ToDictionary(e => e.Name, StringComparer.OrdinalIgnoreCase);
        var goalies04 = Goalies(tdb04);
        var helms = sources.Select(s => (s, Helms(s.GoaliesViv), Goalies(s.Tdb))).ToList();
        string Own(int art) => $"PMSK{art:D4}.fsh";

        var list = new Dictionary<string, string>();
        int total = 0;
        foreach (var (season, tdb) in seasons)
        {
            var roster = Goalies(tdb);
            var added = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
            var dropped = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var own = helms.FirstOrDefault(h => h.s.Season == season);
            if (own.s is not null)
            {
                var (_, bySrcArt, srcGoalies) = own;
                foreach (var (name, sg) in srcGoalies)
                    if (bySrcArt.TryGetValue(sg.Art, out var bank) && roster.TryGetValue(name, out var g))
                        added[Own(g.Art)] = Mask(base04, names04, g, bank);
                // NHL 2004's own mask of a goalie who now plays elsewhere would show his old team.
                foreach (var (name, g) in roster)
                    if (!added.ContainsKey(Own(g.Art)) && names04.ContainsKey(Own(g.Art))
                        && goalies04.TryGetValue(name, out var then) && then.Team != g.Team)
                        dropped.Add(Own(g.Art));
            }
            else
            {
                foreach (var (src, bySrcArt, srcGoalies) in helms.OrderBy(h => h.s.Season))
                    foreach (var (name, sg) in srcGoalies)
                        if (bySrcArt.TryGetValue(sg.Art, out var bank) && roster.TryGetValue(name, out var g) && g.Team == sg.Team
                            && !names04.ContainsKey(Own(g.Art)) && !added.ContainsKey(Own(g.Art)))
                            added[Own(g.Art)] = Mask(base04, names04, g, bank);
            }
            if (added.Count == 0 && dropped.Count == 0) continue;

            var items = new List<BigfItem>();
            foreach (var e in base04.Entries)
                if (!added.ContainsKey(e.Name) && !dropped.Contains(e.Name))
                {
                    var entry = e;
                    items.Add(new BigfItem(e.Name, e.Size, s => base04.CopyTo(entry, s)));
                }
            items.AddRange(added.Select(a => BigfItem.Of(a.Key, RefPack.Store(a.Value))));
            items.Sort((x, y) => StringComparer.OrdinalIgnoreCase.Compare(x.Name, y.Name));
            var path = SeasonFile(ws, season);
            using (var fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20))
                BigfWriter.Write(fs, items);
            using (var fs = File.OpenRead(path)) list[season] = Convert.ToHexStringLower(SHA256.HashData(fs));
            int news = added.Keys.Count(k => !names04.ContainsKey(k));
            log?.Report(UiText.T($"  {season}: {added.Count} Masken ({news} neu)", $"  {season}: {added.Count} masks ({news} new)"));
            total += news;
        }
        File.WriteAllText(ListPath(ws), JsonSerializer.Serialize(list));
        return total;
    }

    /// <summary>The team's mask bank (pads in its colours) with the mask picture of NHL 06/07.</summary>
    private static byte[] Mask(VivArchive base04, Dictionary<string, VivEntry> names04, Goalie g, byte[] helm)
    {
        var entry = names04.GetValueOrDefault($"TMSK{g.TeamArt:D4}.fsh") ?? names04.GetValueOrDefault($"PMSK{g.Art:D4}.fsh")
                    ?? names04["TMSK0000.fsh"];
        var template = RefPack.Unwrap(base04.Read(entry));
        return JerseyImport.ConvertBank(template, [helm]);
    }

    /// <summary>
    /// goalies_helm_nnnn.fsh (NHL 2005: goalies_nnnn.fsh) of goalies.viv by nnnn (the goalie's ART_ in that game), without the ones
    /// that do not fit NHL 2004 (measured on all masks of NHL 07, docs\10-nachfolger-import.md):
    /// NHL 07's new mask model (its texture has a dark hole where NHL 2004's shows cage and face; face
    /// area at most 21 of 255 bright, real masks from 72), placeholders that stand in for many goalies
    /// (one picture used 4 or 12 times; two goalies may share a team design) and single-colour fills.
    /// </summary>
    private static Dictionary<int, byte[]> Helms(byte[] viv)
    {
        const int FaceDark = 40, Flat = 5, Placeholder = 3;
        var found = new List<(int Art, byte[] Bank, string Hash)>();
        foreach (var e in VivArchive.Parse(viv))
        {
            // NHL 06/07: goalies_helm_nnnn.fsh (pads and stick apart); NHL 2005: goalies_nnnn.fsh (mask and pads in one bank)
            var prefix = e.Name.StartsWith("goalies_helm_", StringComparison.OrdinalIgnoreCase) ? "goalies_helm_" : "goalies_";
            if (!e.Name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) || !e.Name.EndsWith(".fsh", StringComparison.OrdinalIgnoreCase)) continue;
            if (!int.TryParse(e.Name.AsSpan(prefix.Length, e.Name.Length - prefix.Length - 4), out var art)) continue;
            var bank = RefPack.Unwrap(viv.AsSpan((int)e.Offset, (int)e.Size).ToArray());
            if (JerseyImport.ShpfEntry(bank, "GMFT") is not { } gmft) continue;
            var img = Fsh.Decode(bank, new FshEntry("GMFT", gmft.Offset));
            if (img.Width != 256 || img.Height != 256) continue;
            var (face, _) = Luma(img, 100, 120, 156, 190);
            var (_, spread) = Luma(img, 0, 0, 256, 256);
            if (face < FaceDark || spread < Flat) continue;
            found.Add((art, bank, Convert.ToHexString(SHA256.HashData(img.Pixels))));
        }
        var uses = found.CountBy(f => f.Hash).ToDictionary(c => c.Key, c => c.Value);
        return found.Where(f => uses[f.Hash] < Placeholder).ToDictionary(f => f.Art, f => f.Bank);
    }

    /// <summary>Mean and standard deviation of the brightness in a rectangle.</summary>
    private static (double Mean, double Deviation) Luma(Bgra32 img, int x0, int y0, int x1, int y1)
    {
        double sum = 0, sq = 0;
        int n = 0;
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
            {
                int i = (y * img.Width + x) * 4;
                double l = 0.114 * img.Pixels[i] + 0.587 * img.Pixels[i + 1] + 0.299 * img.Pixels[i + 2];
                sum += l;
                sq += l * l;
                n++;
            }
        double mean = sum / n;
        return (mean, Math.Sqrt(Math.Max(0, sq / n - mean * mean)));
    }

    /// <summary>Every player of a roster database by name: picture number and team (an NHL club first).</summary>
    private static Dictionary<(string, string), Goalie> Goalies(byte[] tdb)
    {
        // ROST.INDX is a roster slot: PLAY gives its player (SPBT.INDX), TEAM the club of ROST.TEAM (STEA.INDX).
        var db = Tdb.Read(tdb, "SPBT", "DPBT", "ROST", "STEA", "PLAY", "TEAM");
        var clubs = db["STEA"].Records.ToDictionary(r => (long)r["INDX"], r => ((string)r["ABBR"], (int)(long)r["ART_"]));
        var teams = new Dictionary<long, (string, int)>();
        foreach (var r in db["TEAM"].Records)
            if (clubs.TryGetValue((long)r["ID__"], out var club)) teams[(long)r["INDX"]] = club;
        var slots = new Dictionary<long, long>();
        foreach (var r in db["PLAY"].Records) slots.TryAdd((long)r["INDX"], (long)r["ID__"]);
        var teamOf = new Dictionary<long, (string Abbr, int Art)>();
        foreach (var r in db["ROST"].Records)
        {
            if (!teams.TryGetValue((long)r["TEAM"], out var t) || !slots.TryGetValue((long)r["INDX"], out var player)) continue;
            if (!teamOf.TryGetValue(player, out var had) || (had.Art >= NhlTeams && t.Item2 < NhlTeams)) teamOf[player] = t;
        }
        var result = new Dictionary<(string, string), Goalie>();
        foreach (var r in db["SPBT"].Records.Concat(db.TryGetValue("DPBT", out var d) ? d.Records : []))
        {
            var key = (((string)r["FNME"]).ToLowerInvariant(), ((string)r["LNME"]).ToLowerInvariant());
            var team = teamOf.GetValueOrDefault((long)r["INDX"], ("", 0));
            result.TryAdd(key, new Goalie((int)(long)r["ART_"], team.Item1, team.Item2));
        }
        return result;
    }
}
