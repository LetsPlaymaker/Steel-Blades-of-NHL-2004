namespace SteelBlades.Core.Sources;

/// <summary>Kinds of user-supplied source files the launcher understands.</summary>
public enum SourceKind
{
    Disc1Iso,
    Disc2Iso,
    NoCdZip,
    CrackInstaller,
    // A known nhl2004.exe that cannot be used (it still asks for the CD at start-up): reported, never built.
    UnusableExe,
    RtPatchZip,
    SerialImage,
    // Optional: the successors on the same engine. Their pictures fill gaps in NHL 2004.
    // NHL 2005 disc 1 is recognised (so it is not reported as unknown) but not used.
    Nhl05Disc1,
    Nhl05Disc2,
    Nhl06Disc,
    Nhl07Disc,
    // Optional: EA's roster updates. NHL 2004: a .ros (or the zip it came in), the last one is used;
    // NHL 2005: db.viv (October 2004).
    Nhl04RosterUpdate,
    Nhl05RosterUpdate,
    // A known usable nhl2004.exe put into the folder as the file itself (not in a zip or installer).
    LooseExe,
}

/// <summary>A game executable variant identified by its SHA-256.</summary>
/// <param name="AsksForCd">Stops at start-up with "Please run the game from the CDROM" (tested 2026-12-31).</param>
public sealed record ExeVariant(string Id, string Sha256, string Description, bool SafeDiscProtected, bool AsksForCd = false)
{
    /// <summary>A profile can be built with it.</summary>
    public bool Usable => !SafeDiscProtected && !AsksForCd;
}

/// <summary>
/// Hashes that identify input files; none of these files are shipped with Steel Blades.
/// </summary>
public static class KnownFiles
{
    public const string Disc1VolumeId = "NHL 2004 DISC 1";
    public const string Disc2VolumeId = "NHL 2004 DISC 2";
    public const string Nhl05Disc1VolumeId = "NHL 2005 DISC 1";
    public const string Nhl05Disc2VolumeId = "NHL 2005 DISC 2";
    public const string Nhl06VolumeId = "NHL06";
    public const string Nhl07VolumeId = "NHL07";

    public static readonly ExeVariant Retail10 = new(
        "retail-1.0", "df96a45843bb30e266113feb38de18985ec8b2f0565b2533d96c96257277d4ab",
        "Retail v1.0 from disc 1 (SafeDisc 2, does not start on Windows 10/11)", true);

    public static readonly ExeVariant NoCd104Dox = new(
        "nocd-1.04-dox", "ad03cc2613c60018358f66c49fa8a663d8f3645fd06818491fabd5d53c751039",
        "v1.04 without SafeDisc (2004-01-13)", false);

    public static readonly ExeVariant NoCd104Deviance = new(
        "nocd-1.04-deviance", "13de3fecf3829b5f0edecd9c1805205d20f4c158ff39b338c68e86c3bcba01e7",
        "v1.04 (2004-01-07), still asks for the CD at start-up: not usable", false, AsksForCd: true);

    public static IReadOnlyList<ExeVariant> ExeVariants { get; } = [Retail10, NoCd104Dox, NoCd104Deviance];

    public static ExeVariant? IdentifyExeById(string id) => ExeVariants.FirstOrDefault(v => v.Id == id);

    public static ExeVariant? IdentifyExe(string sha256) =>
        ExeVariants.FirstOrDefault(v => v.Sha256.Equals(sha256, StringComparison.OrdinalIgnoreCase));

    /// <summary>EA's NHL 2004 roster updates (.ros, SHA-256) and the month of each, in order.</summary>
    public static readonly IReadOnlyList<(string Sha256, string Month)> Nhl04RosterUpdates =
    [
        ("72387f2117d584c1e4bcfcb0d9f6647d0c950a5d6142c590208fa10bc4050ffa", "2003-12"),
        ("062d252bfded9608026fea9de36ac73a830aabe097c0c21834aebc7f9ec05876", "2004-01"),
        ("6d1d7a5275889f46a0bf9af3f2fdd0bf6ec454cae86e7802eb193af390f43556", "2004-02"),
        ("1c571bccf7873db5ef23d7964ab4bc468f4fe91b664c2049d7b9d52f2b73dd1e", "2004-03"),
    ];

    /// <summary>EA's NHL 2005 roster update of October 2004 (db.viv, SHA-256).</summary>
    public const string Nhl05RosterUpdate = "ba3ce7eb1f3c038915b61acd13d176e98b37ec78af3ed34d6f163f505e25a183";

    public static readonly IReadOnlyDictionary<string, string> RtPatchFiles = new Dictionary<string, string>
    {
        ["NHL2004.RTP"] = "df12880cdb92364d86e79cbafa6cc53843d8b911df6408f54cd83f8563b07239",
        ["NHL2004_EU.RTP"] = "5e9892bd83aee146305f404cdaf5ca94a1f022dcb6cf75d4018af76fee1ced75",
        ["NHL2004_ACH.RTP"] = "c335a70c79d9fb4fed764a8ae1064eac9a925a7aba6f26be7808b95f2d721913",
        ["NHL2004_ONL.RTP"] = "8dbd6b4ab5f495461f5619ec0b4bd4c54eba4930e50b3e045a78e45088d9db67",
        ["NHL2004_ONL_2.RTP"] = "959d86bd6640a2a7af9151d558ce6f5b688d13ebab9b8015088a4fe99304b4f0",
    };
}
