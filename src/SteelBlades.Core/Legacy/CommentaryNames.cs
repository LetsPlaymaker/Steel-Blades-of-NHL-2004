using System.Globalization;
using System.Text;
using SteelBlades.Core.Data;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// The names the play-by-play announcer says (SPBT/DPBT.AUDI → a recording in pbp\audpbpe.big).
///
/// AUDI is EA's number for a person and stays the same from game to game (Jagr is 370 in NHL 2004 and in
/// NHL 07), so a converted player NHL 2004 has a recording for is named, and an unknown number stays silent
/// (EA's own roster updates do the same for rookies). The recordings are surnames: NHL 06/07 give players
/// with the same or a similar-sounding surname one number (Andersson, Coleman, Siivonen/Sihvonen), Ivo Jan
/// the first name "Jan" of the create-player list, and players without a recording a shared one (9000).
/// So a player NHL 2004 did not know is given the number of a NHL 2004 player with his surname, when there
/// is one (Marc-Andre Fleury → Theo Fleury's "Fleury", Mike Richards → "Richards"). Two numbers of the
/// later games belong to other people in NHL 2004 (Nick Maas would be called "Senger", Mark Popovic
/// "Thompson"): such a player gets a surname match or the silent number.
///
/// The bank (required\audmisc\audpbpe.idx, <see cref="Bank"/>) has more names than NHL 2004's roster uses:
/// about 500 recordings of players EA recorded but left out (rookies of 2003/04 such as Horton, Lupul,
/// Semin). A converted player with such a number is named by it. The later games' rosters tell which
/// surname some of them say, so they widen the surname matching (2006/07: Dopita, Holland, Posmyk,
/// Smrek) and show numbers EA gave to someone else. The play-by-play bank has no jersey numbers; the
/// rink announcer (audrinke) says numbers only, never names, so he announces every player anyway.
/// </summary>
public static class CommentaryNames
{
    /// <summary>NHL 06/07's number for players without a recording.</summary>
    public const int Silent = 9000;

    /// <summary>
    /// The names of NHL 2004's play-by-play bank: audpbpe.idx lists its recordings as records
    /// (type &lt;&lt; 24 | number, detail length, detail offset, offset in audpbpe.big) after a header of
    /// 21 counts per type and the record count (offset 84). Player names are type 1 (numbers below 800)
    /// and type 3 (from 801); the number is SPBT.AUDI.
    /// </summary>
    public static HashSet<long> Bank(byte[] idx)
    {
        var names = new HashSet<long>();
        if (idx.Length < 88) return names;
        int count = BitConverter.ToInt32(idx, 84);
        for (int i = 0; i < count && 88 + 16 * i + 16 <= idx.Length; i++)
        {
            uint key = BitConverter.ToUInt32(idx, 88 + 16 * i);
            if (key >> 24 is 1 or 3) names.Add(key & 0xFFFFFF);
        }
        return names;
    }

    /// <summary>What a converted roster is matched against: NHL 2004's players and bank.</summary>
    public sealed class Voices
    {
        internal readonly Dictionary<long, string> ByAudi = new();          // NHL 2004's players: number → surname
        internal readonly Dictionary<string, long> BySurname = new();       // surname → number with a recording
        internal readonly Dictionary<long, HashSet<string>> Unused = new(); // recordings no NHL 2004 player has → surnames of the later games
        internal readonly HashSet<long>? BankNames;

        /// <param name="bank">The bank's names (<see cref="Bank"/>); null: unknown, only NHL 2004's players count.</param>
        /// <param name="later">Roster databases of NHL 2005/06/07 (their own format): who has an unused recording.</param>
        public Voices(byte[] tdb04, HashSet<long>? bank, IEnumerable<byte[]> later)
        {
            BankNames = bank;
            foreach (var r in People(tdb04))
            {
                var key = Key((string)r["LNME"]);
                ByAudi.TryAdd((long)r["AUDI"], key);
                if (key.Length > 0) BySurname.TryAdd(key, (long)r["AUDI"]);
            }
            if (bank is null) return;
            foreach (var tdb in later)
                foreach (var r in People(tdb))
                {
                    long audi = (long)r["AUDI"];
                    var key = Key((string)r["LNME"]);
                    if (!bank.Contains(audi) || ByAudi.ContainsKey(audi) || key.Length == 0) continue;
                    if (!Unused.TryGetValue(audi, out var set)) Unused[audi] = set = [];
                    set.Add(key);
                }
            // an unused recording said for one surname only widens the matching
            foreach (var (audi, keys) in Unused)
                if (keys.Count == 1) BySurname.TryAdd(keys.First(), audi);
        }

        private static IEnumerable<IReadOnlyDictionary<string, object>> People(byte[] tdb)
        {
            var tables = Tdb.Read(tdb, "SPBT", "DPBT");
            return tables.Values.SelectMany(t => t.Records)
                .Where(r => r.ContainsKey("LNME") && r.ContainsKey("AUDI") && !((string)r["LNME"]).Contains("PlaceHolder"));
        }

        internal bool Recorded(long audi) => BankNames?.Contains(audi) ?? true;
    }

    public static byte[] Apply(Voices voices, byte[] roster, out int named, out int corrected)
    {
        named = corrected = 0;
        var byAudi = voices.ByAudi;
        var bySurname = voices.BySurname;
        var db = TdbFile.Parse(roster);
        foreach (var name in new[] { "SPBT", "DPBT" })
        {
            if (!db.Contains(name)) continue;
            var table = db[name];
            var fields = table.Fields.ToDictionary(f => f.Name);
            var records = table.Records.ToList();
            bool changed = false;
            for (int i = 0; i < records.Count; i++)
            {
                var last = (string)table.Get(records[i], fields["LNME"]);
                if (last.Contains("PlaceHolder")) continue;
                long audi = (long)table.Get(records[i], fields["AUDI"]);
                var key = Key(last);
                long? set = null;
                if (byAudi.TryGetValue(audi, out var known))
                {
                    if (Similar(known, key)) continue;                         // his own recording
                    set = bySurname.TryGetValue(key, out var same) ? same : Silent;   // another person's number
                    corrected++;
                }
                else if (voices.Unused.TryGetValue(audi, out var said))
                {
                    if (said.Any(k => Similar(k, key))) continue;              // his own, unused by NHL 2004's roster
                    set = bySurname.TryGetValue(key, out var same) ? same : Silent;
                    corrected++;
                }
                else if (voices.Recorded(audi) && voices.BankNames is not null) continue;   // a recording, said for nobody else we know
                else if (bySurname.TryGetValue(key, out var same))
                {
                    set = same;
                    named++;
                }
                if (set is not { } value) continue;
                var row = table.Fields.ToDictionary(f => f.Name, f => table.Get(records[i], f));
                row["AUDI"] = value;
                records[i] = table.Make(row);
                changed = true;
            }
            if (changed) table.Records = records;
        }
        return db.ToBytes();
    }

    /// <summary>Surname without accents, spaces and punctuation, lower case ("Côté" → "cote").</summary>
    private static string Key(string s)
    {
        var sb = new StringBuilder();
        foreach (var c in s.Replace(' ', ' ').Normalize(NormalizationForm.FormD))
            if (char.IsLetter(c) && CharUnicodeInfo.GetUnicodeCategory(c) != UnicodeCategory.NonSpacingMark)
                sb.Append(char.ToLowerInvariant(c));
        return sb.ToString();
    }

    /// <summary>The same surname, allowing small spelling differences (Holmström / Holmstrom, DuPont / Dupont).</summary>
    private static bool Similar(string a, string b)
    {
        if (a == b) return true;
        // "Erik Dalen" (NHL 2004 puts Jan-Erik Dalen's second first name there) / "Dalen"
        if (Math.Min(a.Length, b.Length) >= 4 && (a.EndsWith(b, StringComparison.Ordinal) || b.EndsWith(a, StringComparison.Ordinal))) return true;
        int d = Distance(a, b);
        return d <= Math.Max(1, Math.Max(a.Length, b.Length) / 4);
    }

    private static int Distance(string a, string b)
    {
        var prev = new int[b.Length + 1];
        var cur = new int[b.Length + 1];
        for (int j = 0; j <= b.Length; j++) prev[j] = j;
        for (int i = 1; i <= a.Length; i++)
        {
            cur[0] = i;
            for (int j = 1; j <= b.Length; j++)
                cur[j] = Math.Min(Math.Min(cur[j - 1] + 1, prev[j] + 1), prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1));
            (prev, cur) = (cur, prev);
        }
        return prev[b.Length];
    }
}
