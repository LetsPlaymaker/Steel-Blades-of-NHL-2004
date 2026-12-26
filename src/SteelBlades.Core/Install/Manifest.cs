using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace SteelBlades.Core.Install;

public sealed record ManifestEntry(string Path, long Size, string Sha256, string Origin);

public sealed record ManifestDifference(string Path, string Problem);

/// <summary>SHA-256 inventory of an installation, used to prove what changed (vision 2.2).</summary>
public sealed class Manifest
{
    /// <summary>Files written into the game folder at run time (logs of the Steel Blades DLL, the launcher's settings); not changes to the install.</summary>
    private static readonly HashSet<string> RuntimeFiles = new(StringComparer.OrdinalIgnoreCase) { "steelblades-d3d8.log", "steelblades-d3d8-2.log", "steelblades-d3d8-player.log", "steelblades.ini" };

    public string Kind { get; init; } = "";
    public DateTimeOffset CreatedUtc { get; init; } = DateTimeOffset.UtcNow;
    public List<ManifestEntry> Entries { get; init; } = [];

    private static readonly JsonSerializerOptions Json = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    };

    public void Save(string path)
    {
        Entries.Sort((a, b) => string.Compare(a.Path, b.Path, StringComparison.OrdinalIgnoreCase));
        File.WriteAllText(path, JsonSerializer.Serialize(this, Json));
    }

    public static Manifest Load(string path) =>
        JsonSerializer.Deserialize<Manifest>(File.ReadAllText(path), Json)
        ?? throw new InvalidDataException($"Empty manifest '{path}'.");

    public static string HashFile(string path)
    {
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20);
        return Convert.ToHexStringLower(SHA256.HashData(fs));
    }

    /// <summary>Compares the files under <paramref name="root"/> with this manifest.</summary>
    public List<ManifestDifference> Verify(string root, bool reportExtraFiles = true)
    {
        var diffs = new List<ManifestDifference>();
        var expected = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var e in Entries)
        {
            expected.Add(e.Path);
            var full = System.IO.Path.Combine(root, e.Path);
            if (!File.Exists(full)) { diffs.Add(new(e.Path, "missing")); continue; }
            var len = new FileInfo(full).Length;
            if (len != e.Size) { diffs.Add(new(e.Path, $"size {len}, expected {e.Size}")); continue; }
            if (!HashFile(full).Equals(e.Sha256, StringComparison.OrdinalIgnoreCase))
                diffs.Add(new(e.Path, "content changed"));
        }
        if (reportExtraFiles)
        {
            foreach (var f in Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories))
            {
                var rel = System.IO.Path.GetRelativePath(root, f);
                if (!expected.Contains(rel) && !RuntimeFiles.Contains(rel)) diffs.Add(new(rel, "not in manifest"));
            }
        }
        return diffs;
    }
}
