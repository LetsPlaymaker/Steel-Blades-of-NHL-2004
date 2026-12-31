using System.Text.Json;

namespace SteelBlades.Core;

/// <summary>
/// Per-machine settings (steelblades.local.json, never committed): where the user's
/// NHL 2004 files are, where the workspace lives, and the user's own serial number.
/// </summary>
public sealed class LocalSettings
{
    public const string FileName = "steelblades.local.json";

    /// <summary>The player's game files; in a release the DISCS folder next to SteelBlades.exe.</summary>
    public string SourceFolder { get; set; } = DiscsFolder;
    public const string DiscsFolder = "DISCS";
    public string Workspace { get; set; } = "work";
    public string? Serial { get; set; }
    /// <summary>Preferred SafeDisc-free executable: "nocd-1.04-dox" (an unusable variant is never picked).</summary>
    public string PreferredExe { get; set; } = "nocd-1.04-dox";

    private static readonly JsonSerializerOptions Json = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
    };

    /// <summary>Writes the settings back (the folders as given, relative to <paramref name="dir"/> where possible).</summary>
    public void Save(string dir)
    {
        var copy = new LocalSettings
        {
            SourceFolder = Relative(dir, SourceFolder),
            Workspace = Relative(dir, Workspace),
            Serial = Serial,
            PreferredExe = PreferredExe,
        };
        File.WriteAllText(Path.Combine(dir, FileName), JsonSerializer.Serialize(copy, Json));
    }

    private static string Relative(string dir, string path)
    {
        var rel = Path.GetRelativePath(dir, path);
        return rel.StartsWith("..", StringComparison.Ordinal) || Path.IsPathRooted(rel) ? path : rel;
    }

    public static LocalSettings Load(string dir)
    {
        var path = Path.Combine(dir, FileName);
        var s = File.Exists(path)
            ? JsonSerializer.Deserialize<LocalSettings>(File.ReadAllText(path), Json) ?? new()
            : new LocalSettings();
        s.SourceFolder = Path.GetFullPath(s.SourceFolder, dir);
        s.Workspace = Path.GetFullPath(s.Workspace, dir);
        return s;
    }
}
