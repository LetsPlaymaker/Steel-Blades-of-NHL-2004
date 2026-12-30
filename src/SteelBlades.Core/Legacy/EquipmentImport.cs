using System.Security.Cryptography;
using System.Text.Json;
using SteelBlades.Core.Archives;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// Newer equipment from NHL 07 (else NHL 06), launcher: "Ausrüstung aus NHL 06/07". NHL 2004 keeps the
/// sticks and skates every player picks from in gamedata\jerseys.viv|common.viv: sticks.fsh (6 × STK0,
/// 256×128: shaft and blade) and skate.fsh (6 × SKSD, 128×128). NHL 06/07 have the same pictures, same
/// size and layout, in gamedata\players.viv (sticks.fsh stick0…, skates.fsh skate0…), with the brands of
/// 2006 (Bauer Vapor XX, Easton Synergy, CCM Vector, Reebok …). Slot n takes their picture n, so a player
/// keeps his slot (and a similar look) with a newer design.
///
/// The import writes both banks into legacy\equipment; <see cref="Overlay"/> builds jerseys.viv with them
/// (on the jersey import's, if there is one) as steelblades\hd\equipment\gamedata\jerseys.viv, opened by
/// d3d8.dll in place of the game's when the ini says [hd] equipment=1.
/// </summary>
public static class EquipmentImport
{
    public const string Group = "equipment";
    public const string GamePath = @"steelblades\hd\equipment\gamedata\jerseys.viv";
    private const int Version = 1;
    private static readonly (string Bank04, string Bank0607, string Prefix)[] Banks =
        [("sticks.fsh", "sticks.fsh", "stick"), ("skate.fsh", "skates.fsh", "skate")];

    private static string Dir(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "equipment");

    /// <summary>Whether the import found NHL 06/07 equipment (the launcher's switch needs it).</summary>
    public static bool Imported(Install.Workspace ws) => File.Exists(Path.Combine(Dir(ws), "equipment.json"));

    /// <summary>Builds the replacement banks from gamedata\players.viv of NHL 07 (preferred) or NHL 06.</summary>
    public static int Run(Install.Workspace ws, byte[]? players06, byte[]? players07, IProgress<string>? log)
    {
        var dir = Dir(ws);
        if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true);
        var src = players07 ?? players06;
        if (src is null) return 0;
        log?.Report(UiText.T("Ausrüstung aus NHL 06/07 wird übernommen …", "Taking equipment from NHL 06/07 …"));
        var common = CommonOf(Path.Combine(ws.BaseDir, JerseyImport.JerseysViv));
        var members = VivArchive.Parse(common).ToDictionary(e => e.Name, e => RefPack.Unwrap(common.AsSpan((int)e.Offset, (int)e.Size).ToArray()), StringComparer.OrdinalIgnoreCase);
        var srcMembers = VivArchive.Parse(src).ToDictionary(e => e.Name, StringComparer.OrdinalIgnoreCase);
        Directory.CreateDirectory(dir);
        int done = 0;
        foreach (var (bank04, bankNew, prefix) in Banks)
        {
            if (!members.TryGetValue(bank04, out var bank) || !srcMembers.TryGetValue(bankNew, out var e)) continue;
            var newBank = RefPack.Unwrap(src.AsSpan((int)e.Offset, (int)e.Size).ToArray());
            var pictures = Fsh.Entries(newBank).Where(x => x.Name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)).ToList();
            var old = Fsh.Entries(bank);
            for (int i = 0; i < old.Count && i < pictures.Count; i++)
            {
                var picture = Fsh.Decode(newBank, pictures[i]);
                var was = Fsh.Decode(bank, old[i]);
                if (picture.Width != was.Width || picture.Height != was.Height) picture = Imaging.Picture.Resize(picture, was.Width, was.Height);
                bank = Fsh.Resized(bank, i, picture);
                done++;
            }
            File.WriteAllBytes(Path.Combine(dir, bank04), bank);
        }
        File.WriteAllText(Path.Combine(dir, "equipment.json"), JsonSerializer.Serialize(new { Version }));
        log?.Report(UiText.T($"  {done} Schläger und Schlittschuhe", $"  {done} sticks and skates"));
        return done;
    }

    /// <summary>jerseys.viv with the new equipment (built once and kept until its sources change), or nothing without an import.</summary>
    public static Install.OverlayFile? Overlay(Install.Workspace ws)
    {
        var dir = Dir(ws);
        if (!File.Exists(Path.Combine(dir, "equipment.json"))) return null;
        var imported = Path.Combine(LegacyImport.Dir(ws), "game", JerseyImport.JerseysViv);
        var source = File.Exists(imported) ? imported : Path.Combine(ws.BaseDir, JerseyImport.JerseysViv);
        var key = string.Join("|", Version, Stamp(source), Stamp(Path.Combine(dir, "equipment.json")));
        var output = Path.Combine(dir, "jerseys.viv");
        var stampFile = output + ".json";
        string? sha = null;
        if (File.Exists(output) && File.Exists(stampFile))
        {
            try
            {
                var s = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(stampFile));
                if (s is not null && s.GetValueOrDefault("key") == key) sha = s.GetValueOrDefault("sha");
            }
            catch (JsonException) { }
        }
        if (sha is null)
        {
            Build(source, dir, output);
            using (var fs = File.OpenRead(output)) sha = Convert.ToHexStringLower(SHA256.HashData(fs));
            File.WriteAllText(stampFile, JsonSerializer.Serialize(new Dictionary<string, string> { ["key"] = key, ["sha"] = sha }));
        }
        return Install.OverlayFile.FromFile(GamePath, output, sha, "legacy:equipment");
    }

    private static string Stamp(string file)
    {
        var info = new FileInfo(file);
        return info.Exists ? $"{info.Length}:{info.LastWriteTimeUtc.Ticks}" : "-";
    }

    private static byte[] CommonOf(string jerseysViv)
    {
        using var viv = VivArchive.Open(jerseysViv);
        return viv.Read(viv.Entries.First(e => e.Name.Equals("common.viv", StringComparison.OrdinalIgnoreCase)));
    }

    private static void Build(string source, string dir, string output)
    {
        using var jerseys = VivArchive.Open(source);
        var items = jerseys.Entries.Select(e =>
        {
            if (!e.Name.Equals("common.viv", StringComparison.OrdinalIgnoreCase)) return new BigfItem(e.Name, e.Size, s => jerseys.CopyTo(e, s));
            var inner = jerseys.Read(e);
            var list = VivArchive.Parse(inner).Select(m =>
            {
                var file = Path.Combine(dir, m.Name);
                return File.Exists(file) ? BigfItem.Of(m.Name, RefPack.Store(File.ReadAllBytes(file)))
                    : new BigfItem(m.Name, m.Size, s => s.Write(inner, (int)m.Offset, (int)m.Size));
            }).ToList();
            return BigfItem.Of(e.Name, BigfWriter.ToBytes(list));
        }).ToList();
        var tmp = output + ".tmp";
        using (var fs = new FileStream(tmp, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20))
            BigfWriter.Write(fs, items);
        File.Move(tmp, output, overwrite: true);
    }
}
