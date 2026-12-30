using System.Security.Cryptography;

namespace SteelBlades.Core.Install;

/// <summary>
/// NHL 2004 keeps the rosters of exhibition play in "My Documents\NHL 2004\DB\NHL 2004 Exh.exh": made
/// from db\db.viv at the first start, then loaded instead of it (with the player's own roster changes).
/// So a new roster database (a Steel Blades update: rookies added, another update month) would not
/// show. When the profile's db.viv is not the one the saves folder's file was made from, the file is
/// put aside as "NHL 2004 Exh.exh.bak-yyyyMMdd-HHmmss" and the game makes a new one. Seasons, dynasties
/// and franchises are separate files and stay.
/// </summary>
public static class ExhibitionRoster
{
    private const string ExhFile = "NHL 2004 Exh.exh";
    private const string Marker = "steelblades-db.sha256";

    /// <summary>Returns the backup's path if a stale file was put aside, else null.</summary>
    public static string? Refresh(string savesDir, string profileGameDir)
    {
        var db = Path.Combine(profileGameDir, "db", "db.viv");
        if (!File.Exists(db)) return null;
        string sha;
        using (var s = File.OpenRead(db)) sha = Convert.ToHexStringLower(SHA256.HashData(s));
        var dir = Path.Combine(savesDir, "NHL 2004", "DB");
        var marker = Path.Combine(dir, Marker);
        var exh = Path.Combine(dir, ExhFile);
        string? had = null;
        try { if (File.Exists(marker)) had = File.ReadAllText(marker).Trim(); }
        catch (IOException) { }
        if (had == sha) return null;
        string? backup = null;
        if (File.Exists(exh))
        {
            backup = $"{exh}.bak-{DateTime.Now:yyyyMMdd-HHmmss}";
            File.Move(exh, backup);
        }
        Directory.CreateDirectory(dir);
        File.WriteAllText(marker, sha);
        return backup;
    }
}
