using System.IO.Compression;
using System.Security.Cryptography;

namespace SteelBlades.Core.Sources;

public sealed record ExtractedExe(ExeVariant Variant, byte[] Bytes);

/// <summary>Gets a known SafeDisc-free nhl2004.exe out of the supplied archives.</summary>
public static class ExeExtractor
{
    /// <summary>The known executable variant this file is itself (any, usable or not); null if it is none.</summary>
    public static ExeVariant? IdentifyFile(string exePath)
    {
        if (new FileInfo(exePath).Length is < 1_000_000 or > 16_000_000) return null;
        using var s = File.OpenRead(exePath);
        return KnownFiles.IdentifyExe(Convert.ToHexStringLower(SHA256.HashData(s)));
    }

    /// <summary>A usable executable put into the folder as the file itself.</summary>
    public static ExtractedExe? FromLooseExe(string exePath) => Identify(File.ReadAllBytes(exePath));

    public static ExtractedExe? FromNoCdZip(string zipPath)
    {
        using var zip = ZipFile.OpenRead(zipPath);
        var entry = zip.Entries.FirstOrDefault(e => e.Name.Equals("nhl2004.exe", StringComparison.OrdinalIgnoreCase));
        if (entry is null) return null;
        using var s = entry.Open();
        using var ms = new MemoryStream();
        s.CopyTo(ms);
        return Identify(ms.ToArray());
    }

    /// <summary>
    /// The "Patch 1.04" download is a self-extracting installer whose payload is a series of
    /// zlib streams. The game executable is one of them; it is found by inflating each stream
    /// and matching the result against the known hashes.
    /// </summary>
    public static ExtractedExe? TryExtractFromCrackInstaller(string exePath) =>
        FindInCrackInstaller(exePath) is { Variant.Usable: true } hit ? hit : null;

    /// <summary>Any known executable in the installer, usable or not (the inventory reports the unusable ones).</summary>
    public static ExtractedExe? FindInCrackInstaller(string exePath)
    {
        var info = new FileInfo(exePath);
        if (info.Length is < 1_000_000 or > 8_000_000) return null;
        var data = File.ReadAllBytes(exePath);
        if (data.Length < 2 || data[0] != 'M' || data[1] != 'Z') return null;
        for (int i = 2; i < data.Length - 2; i++)
        {
            // Each payload record ends its header with a 0x01 flag byte, followed by a zlib
            // header: CMF 0x78, FLG such that (CMF*256+FLG) % 31 == 0.
            if (data[i] != 0x78 || data[i - 1] != 0x01 || ((0x78 << 8) | data[i + 1]) % 31 != 0) continue;
            byte[] output;
            try
            {
                using var z = new ZLibStream(new MemoryStream(data, i, data.Length - i), CompressionMode.Decompress);
                using var ms = new MemoryStream();
                var buf = new byte[1 << 16];
                int n, total = 0;
                // Cheap rejection: a game executable starts with "MZ".
                n = z.Read(buf, 0, 2);
                if (n < 2 || buf[0] != 'M' || buf[1] != 'Z') continue;
                ms.Write(buf, 0, n);
                while ((n = z.Read(buf)) > 0)
                {
                    ms.Write(buf, 0, n);
                    if ((total += n) > 16_000_000) break;
                }
                output = ms.ToArray();
            }
            catch (Exception e) when (e is InvalidDataException or IOException) { continue; }
            if (KnownFiles.IdentifyExe(Convert.ToHexStringLower(SHA256.HashData(output))) is { } known)
                return new ExtractedExe(known, output);
        }
        return null;
    }

    private static ExtractedExe? Identify(byte[] bytes)
    {
        var variant = KnownFiles.IdentifyExe(Convert.ToHexStringLower(SHA256.HashData(bytes)));
        return variant is { Usable: true } ? new ExtractedExe(variant, bytes) : null;
    }
}
