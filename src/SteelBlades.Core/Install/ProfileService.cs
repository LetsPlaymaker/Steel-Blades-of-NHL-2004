using SteelBlades.Core.Sources;

namespace SteelBlades.Core.Install;

/// <summary>State of a profile compared with what the current sources and Steel Blades files would build.</summary>
public enum ProfileState
{
    NoBase,
    Missing,
    Outdated,
    Ready,
}

/// <summary>
/// Creates profiles and keeps them current: when the renderer DLL, a front-end fix or the chosen
/// executable changes, the profile is rebuilt. That is safe because a profile's game folder is
/// fully generated; saved games live in <see cref="Workspace.SavesDir"/>.
/// </summary>
public static class ProfileService
{
    public static ExtractedExe PickExe(LocalSettings settings)
    {
        var inv = SourceInventory.Scan(settings.SourceFolder);
        var candidates = new List<Func<ExtractedExe?>>();
        if (inv.Get(SourceKind.LooseExe) is { } loose) candidates.Add(() => ExeExtractor.FromLooseExe(loose.Path));
        if (inv.Get(SourceKind.NoCdZip) is { } zip) candidates.Add(() => ExeExtractor.FromNoCdZip(zip.Path));
        if (inv.Get(SourceKind.CrackInstaller) is { } inst) candidates.Add(() => ExeExtractor.TryExtractFromCrackInstaller(inst.Path));
        var exes = candidates.Select(c => c()).OfType<ExtractedExe>().ToList();
        return exes.FirstOrDefault(e => e.Variant.Id == settings.PreferredExe) ?? exes.FirstOrDefault()
            ?? throw new InvalidOperationException(UiText.T("Keine nhl2004.exe der Version 1.04 ohne Kopierschutz in DISCS gefunden (siehe README).",
                "No nhl2004.exe of version 1.04 without copy protection found in DISCS (see README)."));
    }

    public static ProfileState Check(Workspace ws, GameProfile profile, string? sourceFolder = null)
    {
        if (!ws.HasBase) return ProfileState.NoBase;
        if (!ws.HasProfile(profile)) return ProfileState.Missing;
        var manifest = Manifest.Load(ws.ProfileManifest(profile));
        var have = manifest.Entries.ToDictionary(e => e.Path, StringComparer.OrdinalIgnoreCase);
        // Built with an executable that turned out not to start (it asks for the CD): build again.
        if (have.TryGetValue(ProfileBuilder.GameExe, out var builtExe) && KnownFiles.IdentifyExe(builtExe.Sha256) is { Usable: false })
            return ProfileState.Outdated;
        var overlay = ProfileOverlay.Build(ws, profile, sourceFolder).ToList();
        // A file an option put there that the overlay no longer has (the extended commentary bank, switched off).
        var paths = new HashSet<string>(overlay.Select(o => o.Path), StringComparer.OrdinalIgnoreCase);
        if (manifest.Entries.Any(e => e.Origin.StartsWith("legacy:", StringComparison.Ordinal) && !paths.Contains(e.Path)))
            return ProfileState.Outdated;
        foreach (var o in overlay)
        {
            var hash = o.Sha256;
            if (!have.TryGetValue(o.Path, out var e) || !e.Sha256.Equals(hash, StringComparison.OrdinalIgnoreCase))
                return ProfileState.Outdated;
            // A file the build wrote but that is no longer there (deleted by hand, antivirus).
            if (!File.Exists(Path.Combine(ws.ProfileGameDir(profile), o.Path))) return ProfileState.Outdated;
        }
        return File.Exists(Path.Combine(ws.ProfileGameDir(profile), ProfileBuilder.GameExe)) ? ProfileState.Ready : ProfileState.Outdated;
    }

    /// <summary>Builds the profile, replacing an existing one.</summary>
    public static void Rebuild(Workspace ws, LocalSettings settings, GameProfile profile, IProgress<string>? log = null)
    {
        var overlay = ProfileOverlay.Build(ws, profile, settings.SourceFolder);
        var exe = PickExe(settings);
        if (Directory.Exists(ws.ProfileDir(profile)))
        {
            Directory.Delete(ws.ProfileDir(profile), recursive: true);
            log?.Report($"removed old profile '{Workspace.ProfileId(profile)}'");
        }
        ProfileBuilder.Build(ws, profile, exe, overlay, log);
    }

    /// <summary>
    /// Makes the profile playable: builds it if it is missing or outdated. <paramref name="playerSaves"/>: also
    /// prepares the player's saves folder (<see cref="ExhibitionRoster"/>); tests use their own folder.
    /// Returns true when the profile had to be built.
    /// </summary>
    public static bool EnsureReady(Workspace ws, LocalSettings settings, GameProfile profile, IProgress<string>? log = null,
                                   bool playerSaves = true)
    {
        bool rebuilt = false;
        switch (Check(ws, profile, settings.SourceFolder))
        {
            case ProfileState.NoBase:
                throw new InvalidOperationException(UiText.T("Das Spiel ist noch nicht gebaut. Bitte zuerst einrichten.", "The game has not been built yet. Please run the setup first."));
            case ProfileState.Missing:
            case ProfileState.Outdated:
                Rebuild(ws, settings, profile, log);
                rebuilt = true;
                break;
        }
        if (playerSaves && ExhibitionRoster.Refresh(Legacy.LegacyImport.SavesDir(ws, profile), ws.ProfileGameDir(profile)) is { } backup)
            log?.Report(UiText.T($"Neue Kaderdaten: alter Exhibition-Kader gesichert ({Path.GetFileName(backup)})",
                                 $"New roster data: old exhibition roster backed up ({Path.GetFileName(backup)})"));
        // An own roster's lineups (UserRosters): its exhibition roster, with the player's settings.
        if (playerSaves) Legacy.UserRosters.PrepareExhibition(ws, profile, Legacy.LegacyImport.SavesDir(ws, profile), log);
        return rebuilt;
    }
}
