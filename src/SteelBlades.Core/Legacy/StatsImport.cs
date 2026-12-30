using SteelBlades.Core.Data;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// Career statistics for a converted roster season (db.viv|nhlstats.tdb).
///
/// nhlstats.tdb holds a row per player and season: SCSP / SCPP (skaters, regular season / playoffs),
/// SCSG / SCPG (goalies), with INDX = the player's SPBT.INDX, YEAR = the season's end year - 1959 and
/// TEAM as abbreviation; S3ST / S3PT the teams' last season. All games of the series share the layout.
/// The converted rosters give most players other numbers than NHL 2004, so NHL 2004's file would show
/// strangers' careers: each season gets the statistics of its own game, matched by name to the players
/// of the converted roster. A player the game lacks (an added rookie) gets his rows from the donor game,
/// up to the season before. NHL 2004 allocates the tables with its own sizes: if a table is longer,
/// the oldest seasons are left out.
///
/// The game starts in the roster season's year (d3d8 seasonyear.cpp, steelblades-year.txt) and its
/// profile pages list only the seasons before it (checked in game with the year at 2003: Jagr's 2003/04
/// and 2005/06 rows were in the file but not shown). Rows of the roster season and later are therefore
/// left out: they would take places in the tables that older, visible seasons need.
/// </summary>
public static class StatsImport
{
    public const string StatsTdb = "nhlstats.tdb";
    private static readonly string[] Careers = ["SCSP", "SCPP", "SCSG", "SCPG"];

    /// <param name="stats04">NHL 2004's nhlstats.tdb (format and table sizes).</param>
    /// <param name="roster">The converted roster (NHL 2004's format).</param>
    /// <param name="source">The season's game: its roster database and nhlstats.tdb.</param>
    /// <param name="donor">The game added players come from, or null.</param>
    /// <param name="endYear">The season's end year (2006 for 2005/06): no row of that season or later
    /// (the game shows the seasons before its start year).</param>
    public static byte[] Build(byte[] stats04, byte[] roster, (byte[] Tdb, byte[] Stats) source, (byte[] Tdb, byte[] Stats)? donor,
                               int endYear, IProgress<string>? log)
    {
        var dst = TdbFile.Parse(stats04);
        var target = Names(roster);   // name -> converted INDX
        var src = TdbFile.Parse(source.Stats);
        var srcIds = Ids(source.Tdb);
        var don = donor is { } d ? (Db: TdbFile.Parse(d.Stats), Ids: Ids(d.Tdb)) : default;
        int lastYear = endYear - 1959 - 1;  // YEAR = end year - 1959: the season before
        var fromSource = new HashSet<long>();
        foreach (var t in Careers)
        {
            if (!dst.Contains(t) || !src.Contains(t)) continue;
            var table = dst[t];
            var rows = new List<Dictionary<string, object>>();
            void Take(TdbFile db, Dictionary<long, (string, string)> ids, bool onlyMissing)
            {
                var s = db[t];
                foreach (var r in s.Records)
                {
                    var row = s.Fields.ToDictionary(f => f.Name, f => s.Get(r, f));
                    if (!ids.TryGetValue((long)row["INDX"], out var name) || !target.TryGetValue(name, out var id)) continue;
                    if (onlyMissing && fromSource.Contains(id)) continue;
                    if ((long)row["YEAR"] > lastYear) continue;
                    row["INDX"] = id;
                    rows.Add(table.Fields.ToDictionary(f => f.Name, f => row.GetValueOrDefault(f.Name, f.Type == 0 ? "" : 0L)));
                }
            }
            Take(src, srcIds, onlyMissing: false);
            foreach (var r in rows) fromSource.Add((long)r["INDX"]);
            if (don.Db is not null && don.Db.Contains(t)) Take(don.Db, don.Ids, onlyMissing: true);
            int dropped = 0;
            if (rows.Count > table.Capacity)
            {
                dropped = rows.Count - table.Capacity;
                var keep = rows.OrderByDescending(r => (long)r["YEAR"]).Take(table.Capacity).ToHashSet();
                rows = [.. rows.Where(keep.Contains)];
            }
            table.Records = [.. rows.Select(table.Make)];
            log?.Report($"  stats {t}: {rows.Count} rows" + (dropped > 0 ? $" ({dropped} oldest left out)" : ""));
        }
        // The teams' last season (S3ST regular season, S3PT playoffs), INDX = STEA.INDX. The games order the
        // teams differently (NHL 06/07 put St. Louis before San Jose): matched by abbreviation.
        var srcTeams = Teams(source.Tdb);
        var dstTeams = Teams(roster).ToDictionary(kv => kv.Value, kv => kv.Key);
        foreach (var t in new[] { "S3ST", "S3PT" })
        {
            if (!dst.Contains(t) || !src.Contains(t) || !src[t].FieldBytes.AsSpan().SequenceEqual(dst[t].FieldBytes)) continue;
            var table = dst[t];
            var s = src[t];
            var rows = new List<Dictionary<string, object>>();
            foreach (var r in s.Records)
            {
                var row = s.Fields.ToDictionary(f => f.Name, f => s.Get(r, f));
                if (!srcTeams.TryGetValue((long)row["INDX"], out var abbr) || !dstTeams.TryGetValue(abbr, out var id)) continue;
                row["INDX"] = id;
                rows.Add(row);
            }
            if (rows.Count != s.Records.Count || rows.Count > table.Capacity) continue;   // keep NHL 2004's if a team is unknown
            table.Records = [.. rows.OrderBy(r => (long)r["INDX"]).Select(table.Make)];
            log?.Report($"  stats {t}: {rows.Count} teams");
        }
        return dst.ToBytes();
    }

    /// <summary>NHL team number (STEA.INDX, league 0) → abbreviation.</summary>
    private static Dictionary<long, string> Teams(byte[] tdb) =>
        Tdb.Read(tdb, "STEA")["STEA"].Records.Where(r => (long)r["LEAG"] == 0)
            .GroupBy(r => ((string)r["ABBR"]).Trim()).Where(g => g.Count() == 1)
            .ToDictionary(g => (long)g.First()["INDX"], g => g.Key);

    /// <summary>Player number → name (first, last; lower case) of a roster database.</summary>
    private static Dictionary<long, (string, string)> Ids(byte[] tdb)
    {
        var result = new Dictionary<long, (string, string)>();
        foreach (var r in Tdb.Read(tdb, "SPBT", "DPBT").Values.SelectMany(t => t.Records))
            result.TryAdd((long)r["INDX"], Key(r));
        return result;
    }

    /// <summary>Name → player number of a roster database; names two players share are left out.</summary>
    private static Dictionary<(string, string), long> Names(byte[] tdb)
    {
        var all = Tdb.Read(tdb, "SPBT", "DPBT").Values.SelectMany(t => t.Records).Where(r => !((string)r["LNME"]).Contains("PlaceHolder")).ToList();
        return all.GroupBy(Key).Where(g => g.Count() == 1).ToDictionary(g => g.Key, g => (long)g.First()["INDX"]);
    }

    private static (string, string) Key(IReadOnlyDictionary<string, object> r) =>
        (((string)r["FNME"]).Trim().ToLowerInvariant(), ((string)r["LNME"]).Trim().ToLowerInvariant());
}
