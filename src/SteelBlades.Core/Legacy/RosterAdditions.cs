using SteelBlades.Core.Data;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// Top rookies a game left out of its own season, added afterwards (docs\10-nachfolger-import.md,
/// "Rookie-Nachträge"). The games of the series came out in September, before the season's rookies had
/// joined the players' union, so NHL 06 has no Crosby, Ovechkin or Phaneuf, and a few others are still
/// listed with their European club. Their data come from a later game of the series as it is (NHL 07,
/// already converted to NHL 2004's format), with the rookie flag set; nothing is made up. A player the
/// season already has at another club moves to his NHL team.
///
/// In the lineup a player takes the place his overall rating gives him among the dressed players of his
/// position: he gets the line assignments of the first one he is better than, who moves down one place,
/// and so on; the last one is no longer dressed.
/// </summary>
public static class RosterAdditions
{
    /// <summary>A player and his NHL team; <paramref name="Number"/> when no later game has his number there.</summary>
    public sealed record Entry(string First, string Last, string Team, int? Number = null);

    /// <summary>Season → players. 2003/04: covered by NHL 2004's March update; 2004/05: no season (lockout).</summary>
    public static readonly IReadOnlyDictionary<string, Entry[]> BySeason = new Dictionary<string, Entry[]>
    {
        [LegacyImport.Rosters.Nhl06] =
        [
            new("Sidney", "Crosby", "PIT"), new("Alexander", "Ovechkin", "WSH"), new("Dion", "Phaneuf", "CGY"),
            new("Thomas", "Vanek", "BUF"), new("Petr", "Prucha", "NYR"), new("Jeff", "Carter", "PHI"),
            new("Mike", "Richards", "PHI"), new("Henrik", "Lundqvist", "NYR"), new("Alexander", "Steen", "TOR"),
            new("Jussi", "Jokinen", "DAL"),
        ],
        [LegacyImport.Rosters.Nhl07] = [new("Anze", "Kopitar", "LA", 11)],
    };

    private static readonly string[] Meta = ["TEAM", "JERS", "CAPT", "INDX"];

    /// <summary>
    /// Applies <paramref name="entries"/> to the player tables of a converted roster (rows by table, in
    /// NHL 2004's format, ROST.TEAM already NHL 2004's TEAM slot). <paramref name="donor"/>: a converted
    /// roster with the players the season lacks.
    /// </summary>
    internal static void Apply(Dictionary<string, List<Dictionary<string, object>>> all, TdbFile dst, TdbFile? donor,
                               IReadOnlyList<Entry> entries, IProgress<string>? log)
    {
        var stea = dst["STEA"].Records.ToDictionary(r => dst["STEA"].Number(r, "INDX"),
            r => (Abbr: dst["STEA"].Text(r, "ABBR"), League: dst["STEA"].Number(r, "LEAG"), Art: dst["STEA"].Number(r, "ART_")));
        var slotTeam = dst["TEAM"].Records.Where(r => stea.ContainsKey(dst["TEAM"].Number(r, "ID__")))
            .ToDictionary(r => dst["TEAM"].Number(r, "INDX"), r => stea[dst["TEAM"].Number(r, "ID__")]);
        // A club: not a national team (league 1) and not an all-star team (NHL league, picture 30 and up).
        bool Club(long slot) => slotTeam.TryGetValue(slot, out var t) && t.League != 1 && !(t.League == 0 && t.Art >= 30);
        long? NhlSlot(string abbr) => slotTeam.Where(kv => kv.Value.Abbr == abbr && kv.Value.Art < 30).Select(kv => (long?)kv.Key).FirstOrDefault();

        var spbt = all["SPBT"];
        var rost = all["ROST"];
        var play = all["PLAY"];
        var playerOf = play.GroupBy(p => (long)p["INDX"]).ToDictionary(g => g.Key, g => (long)g.First()["ID__"]);

        foreach (var e in entries)
        {
            if (NhlSlot(e.Team) is not { } target) { log?.Report($"  rookie {e.First} {e.Last}: no team {e.Team}"); continue; }
            var bio = spbt.FirstOrDefault(r => Same(r, e));
            var donorBio = donor is null ? null : Rows(donor, "SPBT").FirstOrDefault(r => Same(r, e));
            long id;
            Dictionary<string, object>? row;
            if (bio is not null)
            {
                id = (long)bio["INDX"];
                var slots = playerOf.Where(kv => kv.Value == id).Select(kv => kv.Key).ToHashSet();
                if (rost.Any(r => slots.Contains((long)r["INDX"]) && (long)r["TEAM"] == target)) continue;   // already there
                row = rost.FirstOrDefault(r => slots.Contains((long)r["INDX"]) && Club((long)r["TEAM"]));
                if (row is not null) Leave(rost, row, all, playerOf);
            }
            else if (donorBio is not null)
            {
                id = FreeId(all, dst["SPBT"].Field("INDX").BitLength);
                Copy(all, donor!, (long)donorBio["INDX"], id, ["SPBT", "SPAI", "SGAI", "SNHL"]);
                bio = spbt.First(r => (long)r["INDX"] == id);
                row = null;
            }
            else { log?.Report($"  rookie {e.First} {e.Last}: not in any source"); continue; }

            bio["ROOK"] = 1L;
            if (e.Number is { } number) bio["JERS"] = (long)number;
            else if (donorBio is not null) bio["JERS"] = donorBio["JERS"];
            if (row is null)
            {
                // A new roster place: a PLAY slot for the player and a ROST row like the team's others.
                long slot = Enumerable.Range(0, 1 << dst["PLAY"].Field("INDX").BitLength).Select(i => (long)i)
                    .Except(play.Select(p => (long)p["INDX"])).Except(rost.Select(r => (long)r["INDX"])).First();
                var playRow = new Dictionary<string, object>(play[0]) { ["INDX"] = slot, ["ID__"] = id };
                play.Add(playRow);
                playerOf[slot] = id;
                row = rost.First(r => (long)r["TEAM"] == target).ToDictionary(kv => kv.Key, kv => kv.Value);
                row["INDX"] = slot;
                rost.Add(row);
            }
            row["TEAM"] = target;
            row["JERS"] = bio["JERS"];
            row["CAPT"] = 0L;
            foreach (var k in Profile(row)) row[k] = 0L;
            Join(rost, row, all, playerOf);
            log?.Report($"  rookie {e.First} {e.Last} -> {e.Team} #{bio["JERS"]}");
        }
    }

    private static bool Same(Dictionary<string, object> bio, Entry e) =>
        Norm((string)bio["LNME"]) == Norm(e.Last) && (Norm((string)bio["FNME"]).StartsWith(Norm(e.First)) || Norm(e.First).StartsWith(Norm((string)bio["FNME"])));

    private static string Norm(string s) => s.ToLowerInvariant().Replace("-", " ").Replace("'", "").Replace(".", "").Trim();

    private static List<Dictionary<string, object>> Rows(TdbFile db, string table) =>
        db.Contains(table) ? [.. db[table].Records.Select(r => db[table].Fields.ToDictionary(f => f.Name, f => db[table].Get(r, f)))] : [];

    private static long FreeId(Dictionary<string, List<Dictionary<string, object>>> all, int bits)
    {
        var used = new HashSet<long>();
        foreach (var t in new[] { "SPBT", "DPBT" })
            if (all.TryGetValue(t, out var rows)) used.UnionWith(rows.Select(r => (long)r["INDX"]));
        if (all.TryGetValue("PLAY", out var play)) used.UnionWith(play.Select(p => (long)p["ID__"]));
        for (long i = 1; i < 1L << bits; i++) if (!used.Contains(i)) return i;
        throw new InvalidDataException("roster: no free player number.");
    }

    private static void Copy(Dictionary<string, List<Dictionary<string, object>>> all, TdbFile donor, long from, long to, string[] tables)
    {
        foreach (var t in tables)
        {
            if (!all.TryGetValue(t, out var rows)) continue;
            foreach (var r in Rows(donor, t).Where(r => (long)r["INDX"] == from))
            {
                var copy = rows.Count > 0 ? rows[0].Keys.ToDictionary(k => k, k => r.GetValueOrDefault(k, rows[0][k])) : r;
                copy["INDX"] = to;
                rows.Add(copy);
            }
        }
    }

    /// <summary>The line assignment fields of a ROST row (and DRES, dressed).</summary>
    private static IEnumerable<string> Profile(Dictionary<string, object> row) => row.Keys.Where(k => !Meta.Contains(k));

    private static bool Dressed(Dictionary<string, object> row) => Profile(row).Any(k => (long)row[k] != 0);

    private static (long Position, long Overall) Rating(Dictionary<string, object> row, Dictionary<string, List<Dictionary<string, object>>> all,
                                                         Dictionary<long, long> playerOf)
    {
        if (!playerOf.TryGetValue((long)row["INDX"], out var id)) return (-1, -1);
        var bio = all["SPBT"].FirstOrDefault(r => (long)r["INDX"] == id);
        if (bio is null) return (-1, -1);
        long pos = (long)bio["POS_"];
        var ai = all.GetValueOrDefault(pos == 4 ? "SGAI" : "SPAI")?.FirstOrDefault(r => (long)r["INDX"] == id);
        return (pos, ai is not null && ai.TryGetValue("OVER", out var o) ? (long)o : 0);
    }

    /// <summary>
    /// Takes the place the player's rating gives him among his team's dressed players of his position. The
    /// places are ordered by their best line (L1 before L4, G1 before G2); the new player takes the first
    /// place whose player he is better than, everyone from there moves down one place.
    /// </summary>
    private static void Join(List<Dictionary<string, object>> rost, Dictionary<string, object> row,
                             Dictionary<string, List<Dictionary<string, object>>> all, Dictionary<long, long> playerOf)
    {
        var (pos, over) = Rating(row, all, playerOf);
        var holders = rost.Where(r => r != row && r["TEAM"].Equals(row["TEAM"]) && Dressed(r) && Rating(r, all, playerOf).Position == pos)
            .OrderBy(Line).ThenByDescending(r => Profile(r).Count(f => (long)r[f] != 0)).ToList();
        int k = holders.FindIndex(r => over > Rating(r, all, playerOf).Overall);
        if (k < 0)
        {
            if (holders.Count > 0) return;   // not better than any: a reserve
            k = 0;
        }
        var profiles = holders.Select(r => Profile(r).ToDictionary(f => f, f => r[f])).ToList();
        var order = holders.Take(k).Append(row).Concat(holders.Skip(k)).ToList();
        for (int i = k; i < order.Count; i++)
            foreach (var f in Profile(order[i]).ToList())
                order[i][f] = i < profiles.Count ? profiles[i][f] : 0L;
    }

    /// <summary>The best line of a place: 1 for L1xx or G1__, 9 if none.</summary>
    private static int Line(Dictionary<string, object> row) =>
        Profile(row).Where(f => (long)row[f] != 0 && f.Length == 4 && f[0] is 'L' or 'G' && char.IsDigit(f[1]))
            .Select(f => f[1] - '0').DefaultIfEmpty(9).Min();

    /// <summary>The player leaves his club: the best reserve of his position there takes his lines.</summary>
    private static void Leave(List<Dictionary<string, object>> rost, Dictionary<string, object> row,
                              Dictionary<string, List<Dictionary<string, object>>> all, Dictionary<long, long> playerOf)
    {
        if (!Dressed(row)) return;
        var pos = Rating(row, all, playerOf).Position;
        var next = rost.Where(r => r != row && r["TEAM"].Equals(row["TEAM"]) && !Dressed(r) && Rating(r, all, playerOf).Position == pos)
            .MaxBy(r => Rating(r, all, playerOf).Overall);
        if (next is not null)
            foreach (var f in Profile(row)) next[f] = row[f];
    }
}
