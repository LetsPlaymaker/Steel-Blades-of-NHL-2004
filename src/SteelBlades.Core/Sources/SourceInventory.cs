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
    public bool HasModernExe => Get(SourceKind.NoCdZip) is not null || Get(SourceKind.CrackInstaller) is not null;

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
                    case ".iso":
                        var vol = IsoImage.TryReadVolumeId(path);
                        if (vol == KnownFiles.Disc1VolumeId) inv.Files.Add(new(SourceKind.Disc1Iso, path, vol));
                        else if (vol == KnownFiles.Disc2VolumeId) inv.Files.Add(new(SourceKind.Disc2Iso, path, vol));
                        else inv.Problems.Add($"Unknown ISO '{Path.GetFileName(path)}' (volume '{vol}').");
                        break;
                    case ".zip":
                        inv.ClassifyZip(path);
                        break;
                    case ".exe":
                        if (ExeExtractor.TryExtractFromCrackInstaller(path) is { } v)
                            inv.Files.Add(new(SourceKind.CrackInstaller, path, v.Variant.Id));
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
        if (!inv.HasModernExe) inv.Problems.Add("No SafeDisc-free v1.04 executable found (NoCD zip or Patch 1.04 installer).");
        return inv;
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
            if (variant is { SafeDiscProtected: false })
                Files.Add(new(SourceKind.NoCdZip, path, variant.Id));
            else
                Problems.Add($"'{Path.GetFileName(path)}' contains an unknown nhl2004.exe (sha256 {hash}).");
            return;
        }
        var rtps = zip.Entries.Where(e => e.Name.EndsWith(".RTP", StringComparison.OrdinalIgnoreCase)).ToList();
        if (rtps.Count > 0)
        {
            var known = rtps.Count(e => KnownFiles.RtPatchFiles.ContainsKey(e.Name));
            Files.Add(new(SourceKind.RtPatchZip, path, $"{rtps.Count} RTPatch files ({known} known)"));
        }
    }
}
