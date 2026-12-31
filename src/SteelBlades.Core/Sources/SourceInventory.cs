using System.IO.Compression;
using System.Security.Cryptography;
using SteelBlades.Core.Iso;

namespace SteelBlades.Core.Sources;

public sealed record SourceFile(SourceKind Kind, string Path, string Detail);

/// <summary>
/// Finds and identifies the user-supplied NHL 2004 files in a folder.
/// Identification is by content (ISO volume id, archive entries, hashes), not by file name.
/// </summary>
public sealed class SourceInventory
{
    public string Folder { get; }
    public List<SourceFile> Files { get; } = [];
    public List<string> Problems { get; } = [];

    private SourceInventory(string folder) => Folder = folder;

    public SourceFile? Get(SourceKind kind) => Files.FirstOrDefault(f => f.Kind == kind);

    public bool CanInstall => Get(SourceKind.Disc1Iso) is not null && Get(SourceKind.Disc2Iso) is not null;
    public bool HasModernExe => ModernExe is not null;

    /// <summary>The usable 1.04 executable found: a loose file, in a zip or in an installer.</summary>
    public SourceFile? ModernExe => Get(SourceKind.LooseExe) ?? Get(SourceKind.NoCdZip) ?? Get(SourceKind.CrackInstaller);

    public static SourceInventory Scan(string folder)
    {
        var inv = new SourceInventory(Path.GetFullPath(folder));
        foreach (var path in Directory.EnumerateFiles(inv.Folder))
        {
            var ext = Path.GetExtension(path).ToLowerInvariant();
            try
            {
                switch (ext)
                {
                    case ".iso" or ".bin":
                        var vol = IsoImage.TryReadVolumeId(path);
                        SourceKind? kind = vol switch
                        {
                            KnownFiles.Disc1VolumeId => SourceKind.Disc1Iso,
                            KnownFiles.Disc2VolumeId => SourceKind.Disc2Iso,
                            KnownFiles.Nhl05Disc1VolumeId => SourceKind.Nhl05Disc1,
                            KnownFiles.Nhl05Disc2VolumeId => SourceKind.Nhl05Disc2,
                            KnownFiles.Nhl06VolumeId => SourceKind.Nhl06Disc,
                            KnownFiles.Nhl07VolumeId => SourceKind.Nhl07Disc,
                            _ => null,
                        };
                        if (kind is { } k) inv.Files.Add(new(k, path, vol!));
                        else if (vol is not null || ext == ".iso") inv.Problems.Add($"Unknown disc image '{Path.GetFileName(path)}' (volume '{vol}').");
                        break;
                    case ".zip":
                        inv.ClassifyZip(path);
                        break;
                    case ".ros" or ".viv":
                        using (var s = File.OpenRead(path)) inv.ClassifyRosterUpdate(path, Path.GetFileName(path), s);
                        break;
                    case ".exe":
                        // The game executable itself, or an installer that carries it.
                        if (ExeExtractor.IdentifyFile(path) is { } own)
                        {
                            if (own.Usable) inv.Files.Add(new(SourceKind.LooseExe, path, own.Id));
                            else inv.AddUnusable(path, own);
                        }
                        else if (ExeExtractor.FindInCrackInstaller(path) is { } v)
                        {
                            if (v.Variant.Usable) inv.Files.Add(new(SourceKind.CrackInstaller, path, v.Variant.Id));
                            else inv.AddUnusable(path, v.Variant);
                        }
                        break;
                    case ".jpg" or ".jpeg" or ".png":
                        if (Path.GetFileName(path).Contains("serial", StringComparison.OrdinalIgnoreCase))
                            inv.Files.Add(new(SourceKind.SerialImage, path, "serial number image (read manually)"));
                        break;
                }
            }
            catch (Exception e) when (e is IOException or InvalidDataException or UnauthorizedAccessException)
            {
                inv.Problems.Add($"Could not read '{Path.GetFileName(path)}': {e.Message}");
            }
        }
        if (inv.Get(SourceKind.Disc1Iso) is null) inv.Problems.Add("Disc 1 ISO not found.");
        if (inv.Get(SourceKind.Disc2Iso) is null) inv.Problems.Add("Disc 2 ISO not found.");
        if (!inv.HasModernExe) inv.Problems.Add("No SafeDisc-free v1.04 nhl2004.exe found.");
        return inv;
    }

    private void AddUnusable(string path, ExeVariant variant)
    {
        Files.Add(new(SourceKind.UnusableExe, path, variant.Id));
        Problems.Add(variant.SafeDiscProtected
            ? $"'{Path.GetFileName(path)}' is the nhl2004.exe 1.0 from the disc (SafeDisc); it cannot be used."
            : $"'{Path.GetFileName(path)}' contains an nhl2004.exe 1.04 that asks for the CD at start-up; it cannot be used.");
    }

    /// <summary>EA's roster updates, by hash. Detail: "entry|month" (the entry inside a zip, or the file name).</summary>
    private bool ClassifyRosterUpdate(string path, string entry, Stream content)
    {
        var hash = Convert.ToHexStringLower(SHA256.HashData(content));
        if (KnownFiles.Nhl04RosterUpdates.FirstOrDefault(u => u.Sha256 == hash) is { Month: not null } u04)
        {
            Files.Add(new(SourceKind.Nhl04RosterUpdate, path, $"{entry}|{u04.Month}"));
            return true;
        }
        if (hash == KnownFiles.Nhl05RosterUpdate)
        {
            Files.Add(new(SourceKind.Nhl05RosterUpdate, path, $"{entry}|2004-10"));
            return true;
        }
        if (entry.EndsWith(".ros", StringComparison.OrdinalIgnoreCase))
            Problems.Add($"Unknown roster update '{Path.GetFileName(path)}' (sha256 {hash}).");
        return false;
    }

    private void ClassifyZip(string path)
    {
        using var zip = ZipFile.OpenRead(path);
        var exe = zip.Entries.FirstOrDefault(e => e.Name.Equals("nhl2004.exe", StringComparison.OrdinalIgnoreCase));
        if (exe is not null)
        {
            using var s = exe.Open();
            var hash = Convert.ToHexStringLower(SHA256.HashData(s));
            var variant = KnownFiles.IdentifyExe(hash);
            if (variant is { Usable: true })
                Files.Add(new(SourceKind.NoCdZip, path, variant.Id));
            else if (variant is not null)
                AddUnusable(path, variant);
            else
                Problems.Add($"'{Path.GetFileName(path)}' contains an unknown nhl2004.exe (sha256 {hash}).");
            return;
        }
        foreach (var e in zip.Entries.Where(e => e.Name.EndsWith(".ros", StringComparison.OrdinalIgnoreCase) || e.Name.Equals("db.viv", StringComparison.OrdinalIgnoreCase)))
        {
            using var s = e.Open();
            if (ClassifyRosterUpdate(path, e.FullName, s)) return;
        }
        var rtps = zip.Entries.Where(e => e.Name.EndsWith(".RTP", StringComparison.OrdinalIgnoreCase)).ToList();
        if (rtps.Count > 0)
        {
            var known = rtps.Count(e => KnownFiles.RtPatchFiles.ContainsKey(e.Name));
            Files.Add(new(SourceKind.RtPatchZip, path, $"{rtps.Count} RTPatch files ({known} known)"));
        }
    }
}
