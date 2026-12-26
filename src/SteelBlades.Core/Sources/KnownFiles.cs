namespace SteelBlades.Core.Sources;

/// <summary>Kinds of user-supplied source files the launcher understands.</summary>
public enum SourceKind
{
    Disc1Iso,
    Disc2Iso,
    NoCdZip,
    CrackInstaller,
    RtPatchZip,
    SerialImage,
}

/// <summary>A game executable variant identified by its SHA-256.</summary>
public sealed record ExeVariant(string Id, string Sha256, string Description, bool SafeDiscProtected);

/// <summary>
/// Hashes of files from the myabandonware.com NHL 2004 page, as scanned on 2026-12-23.
/// These identify inputs; none of these files are shipped with Steel Blades.
/// </summary>
public static class KnownFiles
{
    public const string Disc1VolumeId = "NHL 2004 DISC 1";
    public const string Disc2VolumeId = "NHL 2004 DISC 2";

    public static readonly ExeVariant Retail10 = new(
        "retail-1.0", "df96a45843bb30e266113feb38de18985ec8b2f0565b2533d96c96257277d4ab",
        "Retail v1.0 from disc 1 (SafeDisc 2, does not start on Windows 10/11)", true);

    public static readonly ExeVariant NoCd104Dox = new(
        "nocd-1.04-dox", "ad03cc2613c60018358f66c49fa8a663d8f3645fd06818491fabd5d53c751039",
        "v1.04 without SafeDisc, from 'NoCD For version 1.04' zip (2004-01-13)", false);

    public static readonly ExeVariant NoCd104Deviance = new(
        "nocd-1.04-deviance", "13de3fecf3829b5f0edecd9c1805205d20f4c158ff39b338c68e86c3bcba01e7",
        "v1.04 without SafeDisc, embedded in 'Patch 1.04' installer (2004-01-07)", false);

    public static IReadOnlyList<ExeVariant> ExeVariants { get; } = [Retail10, NoCd104Dox, NoCd104Deviance];

    public static ExeVariant? IdentifyExe(string sha256) =>
        ExeVariants.FirstOrDefault(v => v.Sha256.Equals(sha256, StringComparison.OrdinalIgnoreCase));

    public static readonly IReadOnlyDictionary<string, string> RtPatchFiles = new Dictionary<string, string>
    {
        ["NHL2004.RTP"] = "df12880cdb92364d86e79cbafa6cc53843d8b911df6408f54cd83f8563b07239",
        ["NHL2004_EU.RTP"] = "5e9892bd83aee146305f404cdaf5ca94a1f022dcb6cf75d4018af76fee1ced75",
        ["NHL2004_ACH.RTP"] = "c335a70c79d9fb4fed764a8ae1064eac9a925a7aba6f26be7808b95f2d721913",
        ["NHL2004_ONL.RTP"] = "8dbd6b4ab5f495461f5619ec0b4bd4c54eba4930e50b3e045a78e45088d9db67",
        ["NHL2004_ONL_2.RTP"] = "959d86bd6640a2a7af9151d558ce6f5b688d13ebab9b8015088a4fe99304b4f0",
    };
}
