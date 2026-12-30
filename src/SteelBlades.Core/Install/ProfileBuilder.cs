using System.ComponentModel;
using System.Runtime.InteropServices;
using SteelBlades.Core.Sources;

namespace SteelBlades.Core.Install;

/// <summary>
/// Creates a playable profile from the base installation. Unchanged files are NTFS hard links
/// (no extra disk space); every file the profile replaces is a real, separate copy, so the
/// base and the other profile stay untouched (vision 4.3).
/// </summary>
public static partial class ProfileBuilder
{
    public const string GameExe = "nhl2004.exe";

    public static Manifest Build(Workspace ws, GameProfile profile, ExtractedExe exe, IReadOnlyList<OverlayFile> overlay,
                                 IProgress<string>? log = null)
    {
        if (!ws.HasBase) throw new InvalidOperationException("Install the base first.");
        if (ws.HasProfile(profile)) throw new InvalidOperationException($"Profile '{Workspace.ProfileId(profile)}' already exists.");
        var baseManifest = Manifest.Load(ws.BaseManifest);
        var gameDir = ws.ProfileGameDir(profile);
        var partial = gameDir + ".partial";
        if (Directory.Exists(partial)) Directory.Delete(partial, recursive: true);

        // Files written as real copies instead of links: the executable and the overlay.
        var replaced = new HashSet<string>(overlay.Select(o => o.Path), StringComparer.OrdinalIgnoreCase) { GameExe };

        var manifest = new Manifest { Kind = $"profile-{Workspace.ProfileId(profile)}" };
        foreach (var e in baseManifest.Entries)
        {
            if (replaced.Contains(e.Path)) continue;
            var src = Path.Combine(ws.BaseDir, e.Path);
            var dst = Path.Combine(partial, e.Path);
            Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
            if (!CreateHardLink(dst, src, IntPtr.Zero))
                throw new Win32Exception(Marshal.GetLastWin32Error(), $"Hard link failed for {e.Path}");
            manifest.Entries.Add(e with { Origin = "base" });
        }
        foreach (var dir in Directory.EnumerateDirectories(ws.BaseDir, "*", SearchOption.AllDirectories))
            Directory.CreateDirectory(Path.Combine(partial, Path.GetRelativePath(ws.BaseDir, dir)));

        File.WriteAllBytes(Path.Combine(partial, GameExe), exe.Bytes);
        manifest.Entries.Add(new ManifestEntry(GameExe, exe.Bytes.Length, exe.Variant.Sha256, exe.Variant.Id));
        foreach (var o in overlay)
        {
            var dst = Path.Combine(partial, o.Path);
            Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
            // Large overlay files (the extended commentary bank, 250 MB) are linked like the base files;
            // the import writes them as new files, so a link never sees a later change.
            if (o.SourceFile is not null && !(o.Length > 64 << 20 && CreateHardLink(dst, o.SourceFile, IntPtr.Zero)))
                File.Copy(o.SourceFile, dst, overwrite: true);
            else File.WriteAllBytes(dst, o.Bytes);
            manifest.Entries.Add(new ManifestEntry(o.Path, o.Length, o.Sha256, o.Origin));
        }

        Directory.CreateDirectory(ws.ProfileDir(profile));
        Directory.Move(partial, gameDir);
        manifest.Save(ws.ProfileManifest(profile));
        log?.Report($"profile '{Workspace.ProfileId(profile)}' created with {exe.Variant.Id}");
        return manifest;
    }

    [LibraryImport("kernel32.dll", EntryPoint = "CreateHardLinkW", StringMarshalling = StringMarshalling.Utf16, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool CreateHardLink(string newFile, string existingFile, IntPtr reserved);
}
