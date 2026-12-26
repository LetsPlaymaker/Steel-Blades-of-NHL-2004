namespace SteelBlades.Core.Install;

/// <summary>Game profiles from the vision: two variants that must never overwrite each other.</summary>
public enum GameProfile
{
    Classic,
    SteelBlades,
}

/// <summary>
/// Folder layout of a Steel Blades workspace:
/// <code>
/// base/                      pristine v1.0 installation from the ISOs, never launched
/// base.manifest.json
/// profiles/&lt;id&gt;/game/       playable copy (hard links to base + replaced files)
/// profiles/&lt;id&gt;/manifest.json
/// logs/
/// </code>
/// </summary>
public sealed class Workspace(string root)
{
    public string Root { get; } = Path.GetFullPath(root);
    public string BaseDir => Path.Combine(Root, "base");
    public string BaseManifest => Path.Combine(Root, "base.manifest.json");
    public string LogsDir => Path.Combine(Root, "logs");
    public string NativeBuildDir => Path.Combine(Root, "build");

    public static string ProfileId(GameProfile p) => p switch
    {
        GameProfile.Classic => "classic",
        GameProfile.SteelBlades => "steelblades",
        _ => throw new ArgumentOutOfRangeException(nameof(p)),
    };

    public string ProfileDir(GameProfile p) => Path.Combine(Root, "profiles", ProfileId(p));
    public string ProfileGameDir(GameProfile p) => Path.Combine(ProfileDir(p), "game");
    public string ProfileManifest(GameProfile p) => Path.Combine(ProfileDir(p), "manifest.json");

    /// <summary>
    /// Saved games and settings of a profile (the game's "Documents\NHL 2004"), outside the
    /// rebuildable profile copy. Test runs use their own folder and never touch the player's saves.
    /// </summary>
    public string SavesDir(GameProfile p, bool test = false) => Path.Combine(Root, "saves", ProfileId(p) + (test ? "-test" : ""));

    public bool HasBase => File.Exists(BaseManifest) && Directory.Exists(BaseDir);
    public bool HasProfile(GameProfile p) => File.Exists(ProfileManifest(p));
}
