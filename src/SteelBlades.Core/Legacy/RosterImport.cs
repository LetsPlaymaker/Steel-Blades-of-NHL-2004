using SteelBlades.Core.Data;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// The rosters of NHL 2005 (2004/05), NHL 06 (2005/06) or NHL 07 (2006/07) in NHL 2004's database format.
///
/// The PC databases of the three games have the same tables. Players: SPBT (bios), SPAI (skater
/// ratings), SGAI (goalie ratings), the draft prospects DPBT/DPAI/DGAI, PLAY (roster slots: slot →
/// bio; a player has one per team he plays for, NHL club, national team, all-star team), ROST (team
/// slot, lines, jersey number), FREE (free agents' slots), SNHL (contracts). Teams, arenas and
/// leagues (STEA, TEAM, AREN, SARE, ETST, SSTT) stay NHL 2004's, so logos, jerseys, arenas and
/// commentary keep working; ROST.TEAM is mapped through TEAM/STEA by the team's abbreviation.
/// Teams the successor added take the place of the one they replaced in the same league (Mora IK
/// for Leksands IF, Freiburg (2004/05) and Wolfsburg (2005/06) for Schwenningen); others (Davos,
/// Denmark) are left out.
///
/// Values: fields are taken by name and cut to NHL 2004's widths. The ratings of NHL 2005/06 are
/// 3-5 points lower on average, so each rating is mapped onto NHL 2004's distribution (same rank,
/// NHL 2004's value). Shot accuracy/power are split in two in the successors (snap/wrist), NHL 2004 has
/// one each: their mean. Ratings NHL 06 dropped (overall) come from a linear fit on NHL 2004's own
/// players. Players NHL 2004 already has (same name) keep its picture number (3D head and photo),
/// commentator name and equipment looks.
/// </summary>
public static class RosterImport
{
    private static readonly string[] PlayerTables = ["SPBT", "SPAI", "SGAI", "DPBT", "DPAI", "DGAI", "PLAY", "ROST", "FREE", "SNHL"];

    private static readonly Dictionary<string, string> Replaces = new(StringComparer.Ordinal) { ["MIK"] = "LIF", ["WGA"] = "SWW", ["WFR"] = "SWW" };

    private static readonly HashSet<string> SkaterRatings =
        ["BALA", "PENA", "FACE", "ACCE", "SPEE", "POTE", "DEKG", "CHKG", "TOUG", "PUCK", "AGIL", "HERO", "AGGR", "PRES", "PASS", "ENDU", "INJU", "ACCU", "SHPW", "OVER"];

    private static readonly HashSet<string> GoalieRatings =
        ["BRKA", "REBC", "SREC", "SPEE", "POKE", "INTE", "POTE", "TOUG", "AGIL", "5HOL", "PASS", "ENDU", "GSH_", "SSH_", "GSL_", "SSL_", "OVER"];

    /// <summary>Bio fields kept from NHL 2004 for players it already has: looks, head/photo, commentary.</summary>
    private static readonly string[] KeepFrom04 = ["ART_", "AUDI", "HBRA", "HELM", "NECK", "STIC", "SKIN", "PORT"];

    /// <summary>NHL 2004's database with the successor's players. <paramref name="log"/> gets a summary.</summary>
    /// <paramref name="additions"/>: players to add or move (<see cref="RosterAdditions"/>), from the season itself
    /// or from <paramref name="donor"/>, another converted roster.
    public static byte[] Convert(byte[] tdb04, byte[] tdbSource, Func<int, bool> hasPhoto, IProgress<string>? log = null,
                                 IReadOnlyList<RosterAdditions.Entry>? additions = null, byte[]? donor = null)
    {
        var dst = TdbFile.Parse(tdb04);
        var src = TdbFile.Parse(tdbSource);
        var orig = TdbFile.Parse(tdb04);

        // ---- teams: source TEAM slot -> NHL 2004 TEAM slot
        var teamMap = TeamMap(src, dst, log);

        // ---- bios: NHL 2004's player of the same name; ids above NHL 2004's 12 bits get free ids
        var bios04 = new Dictionary<(string, string), byte[]>();
        var sp04 = orig["SPBT"];
        foreach (var r in sp04.Records) bios04.TryAdd(Key(sp04, r), r);
        int idBits = dst["SPBT"].Field("INDX").BitLength;
        var srcIds = src["SPBT"].Records.Select(r => src["SPBT"].Number(r, "INDX"))
            .Concat(src["DPBT"].Records.Select(r => src["DPBT"].Number(r, "INDX"))).ToHashSet();
        var idMap = new Dictionary<long, long>();
        long next = 0;
        foreach (var id in srcIds.Where(i => i >= 1L << idBits).Order())
        {
            while (srcIds.Contains(next) || idMap.ContainsValue(next)) next++;
            idMap[id] = next++;
        }
        long Id(long id) => idMap.GetValueOrDefault(id, id);

        // ---- birth state/country (STAT): an index into SSTT, which NHL 2004 has with fewer entries
        var stateMap = StateMap(src, dst, orig);

        // ---- slots of teams that are left out
        var srcRost = src["ROST"];
        var dropSlots = srcRost.Records.Where(r => !teamMap.ContainsKey(srcRost.Number(r, "TEAM")))
            .Select(r => srcRost.Number(r, "INDX")).ToHashSet();

        // ---- copy the player tables
        int kept = 0, added = 0;
        var all = new Dictionary<string, List<Dictionary<string, object>>>();
        foreach (var name in PlayerTables)
        {
            if (!src.Contains(name) || !dst.Contains(name)) continue;
            var s = src[name];
            var d = dst[name];
            var reference = orig[name];
            var rows = new List<Dictionary<string, object>>();
            foreach (var r in s.Records)
            {
                var row = s.Fields.ToDictionary(f => f.Name, f => s.Get(r, f));
                switch (name)
                {
                    case "SPBT" or "DPBT":
                        row["INDX"] = Id((long)row["INDX"]);
                        var known = name == "SPBT" ? bios04.GetValueOrDefault(Key(s, r)) : null;
                        if (row.TryGetValue("STAT", out var stat)) row["STAT"] = stateMap((long)stat);
                        Bio(row, d, known, reference, hasPhoto);
                        if (name == "SPBT") { if (known is null) added++; else kept++; }
                        break;
                    case "SPAI" or "SGAI" or "DPAI" or "DGAI":
                        row["INDX"] = Id((long)row["INDX"]);
                        if (row.ContainsKey("SACC") && row.ContainsKey("WACC")) row["ACCU"] = ((long)row["SACC"] + (long)row["WACC"] + 1) / 2;
                        if (row.ContainsKey("SPOW") && row.ContainsKey("WPOW")) row["SHPW"] = ((long)row["SPOW"] + (long)row["WPOW"] + 1) / 2;
                        break;
                    case "PLAY":
                        if (dropSlots.Contains((long)row["INDX"])) continue;
                        row["ID__"] = Id((long)row["ID__"]);
                        break;
                    case "ROST":
                        if (!teamMap.TryGetValue((long)row["TEAM"], out var team)) continue;
                        row["TEAM"] = team;
                        break;
                    case "SNHL":
                        row["INDX"] = Id((long)row["INDX"]);
                        break;
                }
                rows.Add(row);
            }
            if (name is "SPAI" or "DPAI") Ratings(rows, d, reference, SkaterRatings, orig, s.Has("OVER"), goalie: false);
            if (name is "SGAI" or "DGAI") Ratings(rows, d, reference, GoalieRatings, orig, s.Has("OVER"), goalie: true);
            // fields NHL 2004 has and the source does not: NHL 2004's most common value
            foreach (var f in d.Fields)
                if (!s.Has(f.Name) && f.Name is not ("ACCU" or "SHPW" or "OVER") && reference.Records.Count > 0)
                {
                    var mode = reference.Records.GroupBy(x => reference.Get(x, f)).MaxBy(g => g.Count())!.Key;
                    foreach (var row in rows) row.TryAdd(f.Name, mode);
                }
            all[name] = rows;
        }
        if (additions is { Count: > 0 }) RosterAdditions.Apply(all, dst, donor is null ? null : TdbFile.Parse(donor), additions, log);
        Fit(all, dst, log);
        foreach (var (name, rows) in all) dst[name].Records = [.. rows.Select(dst[name].Make)];
        var used = dst["ROST"].Records.Select(r => dst["ROST"].Number(r, "TEAM")).ToHashSet();
        var empty = orig["ROST"].Records.Select(r => orig["ROST"].Number(r, "TEAM")).Distinct().Where(t => !used.Contains(t)).ToList();
        if (empty.Count > 0) log?.Report($"  warning: teams without players: {string.Join(", ", empty)}");
        log?.Report($"  {dst["SPBT"].Records.Count} players ({kept} known to NHL 2004, {added} new), " +
                    $"{dst["ROST"].Records.Count} roster places, {dst["SGAI"].Records.Count} goalies");
        return dst.ToBytes();
    }

    /// <summary>
    /// NHL 2004 allocates its tables with the sizes of its own file (a larger table crashes the game at
    /// start), and NHL 2005/06 carry more: goalies, contracts (deeper NHL rosters), roster slots. Trimmed
    /// in this order until everything fits: goalies without a team; the weakest reserves (not dressed) of
    /// NHL clubs with more than 31 players; free agents, weakest first; then reserves of the largest clubs.
    /// </summary>
    private static void Fit(Dictionary<string, List<Dictionary<string, object>>> t, TdbFile dst, IProgress<string>? log)
    {
        long L(Dictionary<string, object> r, string f) => System.Convert.ToInt64(r[f]);
        int Cap(string name) => dst[name].Capacity;
        var stea = dst["STEA"];
        var nhlTeams = stea.Records.Where(r => stea.Number(r, "LEAG") == 0).Select(r => stea.Number(r, "INDX")).ToHashSet();
        var allStars = stea.Records.Where(r => stea.Text(r, "ABBR") is "EAS" or "WES" or "NA" or "WOR").Select(r => stea.Number(r, "INDX")).ToHashSet();
        var team = dst["TEAM"];
        var nhlSlots = team.Records.Where(r => nhlTeams.Contains(team.Number(r, "ID__"))).Select(r => team.Number(r, "INDX")).ToHashSet();
        var clubSlots = team.Records.Where(r => nhlTeams.Contains(team.Number(r, "ID__")) && !allStars.Contains(team.Number(r, "ID__")))
            .Select(r => team.Number(r, "INDX")).ToHashSet();
        var overall = t["SPAI"].Concat(t["SGAI"]).GroupBy(r => L(r, "INDX")).ToDictionary(g => g.Key, g => L(g.First(), "OVER"));
        long Over(long bio) => overall.GetValueOrDefault(bio, 0);

        Dictionary<long, long> SlotBio() => t["PLAY"].ToDictionary(r => L(r, "INDX"), r => L(r, "ID__"));
        int removedGoalies = 0, removedFree = 0, removedDepth = 0;

        // 1. goalies on no team
        var slotBio = SlotBio();
        var rostered = t["ROST"].Select(r => slotBio.GetValueOrDefault(L(r, "INDX"), -1)).ToHashSet();
        var spare = t["SGAI"].Select(r => L(r, "INDX")).Where(b => !rostered.Contains(b)).OrderBy(Over)
            .Take(Math.Max(0, t["SGAI"].Count - Cap("SGAI"))).ToHashSet();
        if (spare.Count > 0)
        {
            removedGoalies = spare.Count;
            var slots = t["PLAY"].Where(r => spare.Contains(L(r, "ID__"))).Select(r => L(r, "INDX")).ToHashSet();
            t["SGAI"].RemoveAll(r => spare.Contains(L(r, "INDX")));
            t["SPBT"].RemoveAll(r => spare.Contains(L(r, "INDX")));
            t["SNHL"].RemoveAll(r => spare.Contains(L(r, "INDX")));
            t["FREE"].RemoveAll(r => slots.Contains(L(r, "INDX")));
            t["PLAY"].RemoveAll(r => slots.Contains(L(r, "INDX")));
        }

        // 2./3. contracts: one per player on an NHL team or a free agent
        HashSet<long> Contracted()
        {
            var sb = SlotBio();
            return [.. t["ROST"].Where(r => nhlSlots.Contains(L(r, "TEAM"))).Select(r => sb.GetValueOrDefault(L(r, "INDX"), -1))
                .Concat(t["FREE"].Select(r => sb.GetValueOrDefault(L(r, "INDX"), -1))).Where(b => b >= 0)];
        }
        var need = Contracted();
        bool CutReserve(int above)
        {
            var sb = SlotBio();
            var largest = t["ROST"].Where(r => clubSlots.Contains(L(r, "TEAM"))).GroupBy(r => L(r, "TEAM")).MaxBy(g => g.Count());
            if (largest is null || largest.Count() <= above) return false;
            var cut = largest.Where(r => L(r, "DRES") == 0).MinBy(r => Over(sb.GetValueOrDefault(L(r, "INDX"), -1)));
            if (cut is null) return false;
            t["ROST"].Remove(cut);
            removedDepth++;
            need = Contracted();
            return true;
        }
        // NHL 2004's clubs carry up to about 30 players; deeper rosters lose their weakest reserves first.
        while (need.Count > Cap("SNHL") && CutReserve(31)) { }
        if (need.Count > Cap("SNHL"))
        {
            var sb = SlotBio();
            foreach (var r in t["FREE"].OrderBy(r => Over(sb.GetValueOrDefault(L(r, "INDX"), -1))).ToList())
            {
                if (need.Count <= Cap("SNHL")) break;
                t["FREE"].Remove(r);
                removedFree++;
                need = Contracted();
            }
        }
        while (need.Count > Cap("SNHL") && CutReserve(0)) { }
        t["SNHL"].RemoveAll(r => !need.Contains(L(r, "INDX")));

        // 4. roster slots nothing refers to any more (the draft prospects' stay, as in NHL 2004)
        var used = t["ROST"].Select(r => L(r, "INDX")).Concat(t["FREE"].Select(r => L(r, "INDX"))).ToHashSet();
        var prospects = t["DPBT"].Select(r => L(r, "INDX")).ToHashSet();
        t["PLAY"].RemoveAll(r => !used.Contains(L(r, "INDX")) && !prospects.Contains(L(r, "ID__")));

        // 5. players with no roster slot left (NHL 07: the leagues NHL 2004 does not have), weakest first,
        //    while the bios do not fit.
        int removedBios = 0;
        if (t["SPBT"].Count > Cap("SPBT") || t["SPAI"].Count > Cap("SPAI") || t["SGAI"].Count > Cap("SGAI"))
        {
            var slotted = t["PLAY"].Select(r => L(r, "ID__")).ToHashSet();
            var goalies = t["SGAI"].Select(r => L(r, "INDX")).ToHashSet();
            var loose = new HashSet<long>();
            int bios = t["SPBT"].Count, skaters = t["SPAI"].Count, keepers = t["SGAI"].Count;
            foreach (var bio in t["SPBT"].Select(r => L(r, "INDX")).Where(b => !slotted.Contains(b)).OrderBy(Over))
            {
                if (bios <= Cap("SPBT") && skaters <= Cap("SPAI") && keepers <= Cap("SGAI")) break;
                loose.Add(bio);
                bios--;
                if (goalies.Contains(bio)) keepers--; else skaters--;
            }
            removedBios = loose.Count;
            foreach (var name in new[] { "SPBT", "SPAI", "SGAI", "SNHL" }) t[name].RemoveAll(r => loose.Contains(L(r, "INDX")));
        }

        foreach (var (name, rows) in t)
            if (rows.Count > Cap(name))
                throw new InvalidDataException($"roster import: {name} has {rows.Count} records, NHL 2004 holds {Cap(name)}.");
        if (removedGoalies + removedFree + removedDepth + removedBios > 0)
            log?.Report($"  trimmed to NHL 2004's table sizes: {removedGoalies} goalies without a team, {removedFree} free agents, " +
                        $"{removedDepth} reserve places, {removedBios} players without a team NHL 2004 has");
    }

    private static (string, string) Key(TdbFile.Table t, byte[] r) =>
        (t.Text(r, "FNME").ToLowerInvariant(), t.Text(r, "LNME").ToLowerInvariant());

    private static void Bio(Dictionary<string, object> row, TdbFile.Table d, byte[]? known, TdbFile.Table reference, Func<int, bool> hasPhoto)
    {
        if (known is not null)
        {
            foreach (var f in KeepFrom04) if (reference.Has(f)) row[f] = reference.Get(known, reference.Field(f));
            return;
        }
        // NHL 05/06 count skin tones from 1 and know more sticks, skates and helmets: a choice NHL 2004
        // does not have becomes its most common one (filled in later).
        if (row.TryGetValue("SKIN", out var skin)) row["SKIN"] = Math.Clamp((long)skin - 1, 0, 3);
        foreach (var f in reference.Fields.Where(f => f.Type != 0 && f.BitLength <= 4 && row.ContainsKey(f.Name)))
        {
            long max = reference.Records.Max(r => reference.Number(r, f.Name));
            if (System.Convert.ToInt64(row[f.Name]) > max) row.Remove(f.Name);
        }
        if (d.Has("PORT")) row["PORT"] = hasPhoto((int)(long)row["ART_"]) ? 1L : 0L;
    }

    /// <summary>Each rating onto NHL 2004's distribution of it; overall from a fit if the source lacks it.</summary>
    private static void Ratings(List<Dictionary<string, object>> rows, TdbFile.Table d, TdbFile.Table reference, HashSet<string> ratings,
                                TdbFile orig, bool sourceHasOverall, bool goalie)
    {
        if (reference.Records.Count == 0 || rows.Count == 0) return;
        foreach (var f in d.Fields.Where(f => ratings.Contains(f.Name)))
        {
            if (f.Name == "OVER" && !sourceHasOverall) continue;
            var target = reference.Records.Select(r => (long)reference.Get(r, f)).Order().ToArray();
            var have = rows.Where(r => r.ContainsKey(f.Name)).ToList();
            var values = have.Select(r => System.Convert.ToInt64(r[f.Name])).Order().ToArray();
            if (values.Length == 0) continue;
            foreach (var r in have)
            {
                long v = System.Convert.ToInt64(r[f.Name]);
                int less = LowerBound(values, v), upTo = LowerBound(values, v + 1);
                double p = (less + (upTo - less) / 2.0) / values.Length;
                r[f.Name] = target[Math.Clamp((int)Math.Round(p * (target.Length - 1)), 0, target.Length - 1)];
            }
        }
        if (!sourceHasOverall && d.Has("OVER")) Overall(rows, reference, ratings, goalie);
    }

    private static int LowerBound(long[] a, long v)
    {
        int lo = 0, hi = a.Length;
        while (lo < hi) { int m = (lo + hi) / 2; if (a[m] < v) lo = m + 1; else hi = m; }
        return lo;
    }

    /// <summary>OVER = least-squares fit of NHL 2004's own overall ratings on its other ratings.</summary>
    private static void Overall(List<Dictionary<string, object>> rows, TdbFile.Table reference, HashSet<string> ratings, bool goalie)
    {
        var inputs = reference.Fields.Where(f => ratings.Contains(f.Name) && f.Name != "OVER").Select(f => f.Name).ToArray();
        int k = inputs.Length + 1;
        var ata = new double[k, k];
        var atb = new double[k];
        foreach (var r in reference.Records)
        {
            var x = inputs.Select(n => (double)reference.Number(r, n)).Append(1.0).ToArray();
            double y = reference.Number(r, "OVER");
            for (int i = 0; i < k; i++)
            {
                atb[i] += x[i] * y;
                for (int j = 0; j < k; j++) ata[i, j] += x[i] * x[j];
            }
        }
        for (int i = 0; i < k; i++) ata[i, i] += 1e-3;  // ridge: keeps the solve stable
        var w = Solve(ata, atb);
        long max = reference.Records.Max(r => reference.Number(r, "OVER"));
        foreach (var row in rows)
        {
            double v = w[k - 1];
            for (int i = 0; i < inputs.Length; i++) v += w[i] * (row.TryGetValue(inputs[i], out var x) ? System.Convert.ToDouble(x) : 0);
            row["OVER"] = Math.Clamp((long)Math.Round(v), 0, max);
        }
    }

    private static double[] Solve(double[,] a, double[] b)
    {
        int n = b.Length;
        var m = (double[,])a.Clone();
        var x = (double[])b.Clone();
        for (int c = 0; c < n; c++)
        {
            int p = c;
            for (int r = c + 1; r < n; r++) if (Math.Abs(m[r, c]) > Math.Abs(m[p, c])) p = r;
            for (int j = 0; j < n; j++) (m[c, j], m[p, j]) = (m[p, j], m[c, j]);
            (x[c], x[p]) = (x[p], x[c]);
            for (int r = 0; r < n; r++)
            {
                if (r == c || m[c, c] == 0) continue;
                double f = m[r, c] / m[c, c];
                for (int j = c; j < n; j++) m[r, j] -= f * m[c, j];
                x[r] -= f * x[c];
            }
        }
        for (int i = 0; i < n; i++) x[i] = m[i, i] == 0 ? 0 : x[i] / m[i, i];
        return x;
    }

    /// <summary>Source SSTT index → NHL 2004's index of the same name, else NHL 2004's most common birth place.</summary>
    private static Func<long, long> StateMap(TdbFile src, TdbFile dst, TdbFile orig)
    {
        if (!src.Contains("SSTT") || !dst.Contains("SSTT")) return v => v;
        var s = src["SSTT"];
        var d = dst["SSTT"];
        var byName = d.Records.GroupBy(r => d.Text(r, "NAME")).ToDictionary(g => g.Key, g => d.Number(g.First(), "INDX"), StringComparer.OrdinalIgnoreCase);
        var map = s.Records.ToDictionary(r => s.Number(r, "INDX"), r => byName.TryGetValue(s.Text(r, "NAME"), out var i) ? i : -1);
        var sp = orig["SPBT"];
        long common = sp.Records.GroupBy(r => sp.Number(r, "STAT")).MaxBy(g => g.Count())!.Key;
        return v => map.TryGetValue(v, out var m) && m >= 0 ? m : common;
    }

    /// <summary>Source TEAM slot → NHL 2004 TEAM slot, through STEA abbreviations.</summary>
    private static Dictionary<long, long> TeamMap(TdbFile src, TdbFile dst, IProgress<string>? log)
    {
        Dictionary<long, (string Abbr, long League)> Teams(TdbFile db)
        {
            var stea = db["STEA"];
            var byIndex = stea.Records.ToDictionary(r => stea.Number(r, "INDX"), r => (stea.Text(r, "ABBR"), stea.Number(r, "LEAG")));
            var team = db["TEAM"];
            return team.Records.Where(r => byIndex.ContainsKey(team.Number(r, "ID__")))
                .ToDictionary(r => team.Number(r, "INDX"), r => byIndex[team.Number(r, "ID__")]);
        }
        var s = Teams(src);
        var dTeams = Teams(dst);
        var d = dTeams.GroupBy(kv => kv.Value.Abbr).ToDictionary(g => g.Key, g => g.First().Key, StringComparer.Ordinal);
        var map = new Dictionary<long, long>();
        var unmapped = new List<long>();
        foreach (var (slot, (abbr, _)) in s.OrderBy(kv => kv.Key))
        {
            // A replacement only if the source does not have the replaced team itself.
            var target = Replaces.TryGetValue(abbr, out var r) && !s.Values.Any(v => v.Abbr == r) ? r : abbr;
            if (d.TryGetValue(target, out var slot04) && !map.ContainsValue(slot04)) map[slot] = slot04;
            else unmapped.Add(slot);
        }
        // A club NHL 2004 does not have takes the place of one of its league that got no players
        // (relegated or renamed clubs: NHL 07's Duisburg for Schwenningen, Mora for Malmö). Only the
        // European leagues (1 = national teams and 0 = NHL keep their own).
        var left = new List<string>();
        foreach (var slot in unmapped)
        {
            var (abbr, league) = s[slot];
            var free = league >= 2
                ? dTeams.Where(t => t.Value.League == league && !map.ContainsValue(t.Key)).Select(t => (long?)t.Key).FirstOrDefault()
                : null;
            if (free is { } f)
            {
                map[slot] = f;
                log?.Report($"  {abbr} plays as {dTeams[f].Abbr} (NHL 2004 does not have {abbr})");
            }
            else left.Add(abbr);
        }
        if (left.Count > 0) log?.Report($"  teams NHL 2004 does not have, left out: {string.Join(", ", left)}");
        return map;
    }
}
