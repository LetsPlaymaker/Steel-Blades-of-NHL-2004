using System.Security.Cryptography;
using SteelBlades.Core.Iso;

namespace SteelBlades.Core.Install;

/// <summary>
/// Builds the pristine base installation directly from the two disc images,
/// replacing EA's 2003 installer (which needs SafeDisc and an old Internet Explorer).
/// </summary>
public static class BaseInstaller
{
    public static Manifest Install(string disc1Path, string disc2Path, Workspace ws, IProgress<string>? log = null)
    {
        if (ws.HasBase) throw new InvalidOperationException($"Base installation already exists in '{ws.BaseDir}'.");
        using var disc1 = IsoImage.Open(disc1Path);
        using var disc2 = IsoImage.Open(disc2Path);
        var plan = InstallPlan.Build(disc1, disc2);
        foreach (var w in plan.Warnings) log?.Report("warning: " + w);
        log?.Report($"{plan.Files.Count} files, {plan.TotalBytes / 1048576.0:F0} MiB");

        // Build into a temporary folder and rename at the end, so an aborted run never
        // leaves a half-finished base that looks complete.
        var partial = ws.BaseDir + ".partial";
        if (Directory.Exists(partial)) Directory.Delete(partial, recursive: true);
        Directory.CreateDirectory(partial);
        foreach (var d in plan.Directories) Directory.CreateDirectory(Path.Combine(partial, d));

        var manifest = new Manifest { Kind = "base-1.0" };
        int done = 0;
        foreach (var f in plan.Files)
        {
            var target = Path.Combine(partial, f.TargetPath);
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            using (var outStream = new FileStream(target, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1 << 20))
            {
                var iso = f.Disc == 1 ? disc1 : disc2;
                iso.CopyTo(f.Source, new TeeStream(outStream, hash));
            }
            manifest.Entries.Add(new ManifestEntry(f.TargetPath, f.Source.Size,
                Convert.ToHexStringLower(hash.GetHashAndReset()), $"disc{f.Disc}:{f.Source.Path}"));
            if (++done % 25 == 0) log?.Report($"{done}/{plan.Files.Count}");
        }

        UnpackFrontend(partial, manifest, log);

        Directory.Move(partial, ws.BaseDir);
        manifest.Save(ws.BaseManifest);
        log?.Report($"base installed: {manifest.Entries.Count} files");
        return manifest;
    }

    /// <summary>
    /// Finishes a base installed by an older version of this tool, which copied the discs
    /// but did not yet run the post-install steps.
    /// </summary>
    public static bool CompletePostInstall(Workspace ws, IProgress<string>? log = null)
    {
        if (!ws.HasBase || !File.Exists(Path.Combine(ws.BaseDir, FrontendArchive))) return false;
        var manifest = Manifest.Load(ws.BaseManifest);
        UnpackFrontend(ws.BaseDir, manifest, log);
        manifest.Save(ws.BaseManifest);
        return true;
    }

    private const string FrontendArchive = "fe.viv";

    /// <summary>
    /// EA's setup ends with nhl2004_inst.exe, which runs <c>lumpy.exe -x -v0 fe.viv</c>, deletes
    /// fe.viv and registers the two front-end COM servers. The game's HTML front end and patch
    /// 1.04 expect the unpacked <c>fe\</c> tree. The unpacking is done here; the COM registration
    /// is replaced by a per-profile side-by-side manifest (see <see cref="ProfileBuilder"/>),
    /// so nothing is written to the system registry.
    /// </summary>
    private static void UnpackFrontend(string root, Manifest manifest, IProgress<string>? log)
    {
        var archivePath = Path.Combine(root, FrontendArchive);
        if (!File.Exists(archivePath)) return;
        log?.Report("unpacking the front end (fe.viv)");

        var known = new HashSet<string>(manifest.Entries.Select(e => e.Path), StringComparer.OrdinalIgnoreCase);
        int done = 0;
        using (var viv = Archives.VivArchive.Open(archivePath))
        {
            foreach (var entry in viv.Entries)
            {
                var rel = Archives.VivArchive.SafeRelativePath(entry.Name);
                var target = Path.Combine(root, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
                // FileMode.Create: a repeated run after an interruption overwrites its own output.
                using (var outStream = new FileStream(target, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 16))
                    viv.CopyTo(entry, new TeeStream(outStream, hash));
                if (known.Add(rel))
                    manifest.Entries.Add(new ManifestEntry(rel, entry.Size,
                        Convert.ToHexStringLower(hash.GetHashAndReset()), $"{FrontendArchive}:{entry.Name}"));
                if (++done % 1000 == 0) log?.Report($"  {done}/{viv.Entries.Count}");
            }
        }
        File.Delete(archivePath);
        manifest.Entries.RemoveAll(e => e.Path.Equals(FrontendArchive, StringComparison.OrdinalIgnoreCase));
        log?.Report($"front end unpacked: {done} files");
    }

    /// <summary>Writes to a file and feeds the same bytes into a hash.</summary>
    private sealed class TeeStream(Stream inner, IncrementalHash hash) : Stream
    {
        public override void Write(byte[] buffer, int offset, int count)
        {
            inner.Write(buffer, offset, count);
            hash.AppendData(buffer, offset, count);
        }
        public override bool CanRead => false;
        public override bool CanSeek => false;
        public override bool CanWrite => true;
        public override long Length => inner.Length;
        public override long Position { get => inner.Position; set => throw new NotSupportedException(); }
        public override void Flush() => inner.Flush();
        public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
    }
}
