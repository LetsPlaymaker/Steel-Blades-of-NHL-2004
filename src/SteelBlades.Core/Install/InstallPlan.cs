using System.Text;
using SteelBlades.Core.Iso;

namespace SteelBlades.Core.Install;

/// <summary>One file to copy from a disc image into the installation.</summary>
public sealed record PlannedFile(int Disc, int Group, string TargetPath, IsoEntry Source);

/// <summary>
/// The installation as described by the original EA file list on disc 1
/// (en-us_filelist.txt, lines "disc,group,path"). Group 1 = minimum, 2 = satisfactory,
/// 3 = full install; Steel Blades always installs everything so no disc is needed at runtime.
/// </summary>
public sealed class InstallPlan
{
    public const string FileListName = "en-us_filelist.txt";

    public List<PlannedFile> Files { get; } = [];
    public List<string> Directories { get; } = [];
    public List<string> Warnings { get; } = [];

    public long TotalBytes => Files.Sum(f => f.Source.Size);

    public static InstallPlan Build(IsoImage disc1, IsoImage disc2)
    {
        var listEntry = disc1.Find(FileListName)
            ?? throw new InvalidDataException($"{FileListName} not found on disc 1.");
        var text = Encoding.Latin1.GetString(disc1.ReadAll(listEntry));
        var plan = new InstallPlan();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        foreach (var raw in text.Split('\n'))
        {
            var line = raw.Trim();
            if (line.Length == 0) continue;
            var parts = line.Split(',', 3);
            if (parts.Length != 3 || !int.TryParse(parts[0], out var disc) || !int.TryParse(parts[1], out var group))
            {
                plan.Warnings.Add($"Unreadable file list line: '{line}'");
                continue;
            }
            var iso = disc switch { 1 => disc1, 2 => disc2, _ => null };
            if (iso is null) { plan.Warnings.Add($"Unknown disc {disc} in '{line}'"); continue; }
            var path = parts[2].Trim();

            if (path.EndsWith(" /s", StringComparison.OrdinalIgnoreCase))
            {
                // e.g. "Support\*.* /s": whole directory, recursively
                var dir = path[..path.IndexOf('*')].TrimEnd('\\');
                foreach (var e in iso.Under(dir)) plan.Add(seen, disc, group, e);
            }
            else if (path.EndsWith('\\'))
            {
                plan.Directories.Add(path.TrimEnd('\\'));
            }
            else if (iso.Find(path) is { } entry)
            {
                plan.Add(seen, disc, group, entry);
            }
            else
            {
                plan.Warnings.Add($"Listed file missing on disc {disc}: {path}");
            }
        }
        return plan;
    }

    private void Add(HashSet<string> seen, int disc, int group, IsoEntry e)
    {
        var target = e.Path.TrimStart('/').Replace('/', Path.DirectorySeparatorChar);
        if (seen.Add(target)) Files.Add(new PlannedFile(disc, group, target, e));
    }
}
