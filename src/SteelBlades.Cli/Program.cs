using SteelBlades.Core;
using SteelBlades.Core.Diagnostics;
using SteelBlades.Core.Game;
using SteelBlades.Core.Install;
using SteelBlades.Core.Sources;

// Steel Blades command line: the same core the WPF launcher will use.
//   inventory                      identify the supplied NHL 2004 files
//   install                        build the pristine base installation from the ISOs
//   profile <classic|steelblades> [--rebuild]  create (or recreate) a playable profile
//   verify  <base|classic|steelblades>
//   launch  <classic|steelblades>
//   probe   <classic|steelblades> [seconds] [--second]  run invisibly, report windows and stacks
//   legacy                         take extra player photos, jerseys and rosters from NHL 05/06/07 discs in DISCS

var root = FindRepoRoot();
var settings = LocalSettings.Load(root);
// Tests of a release package: its workspace instead of the repository's (work\).
if (Environment.GetEnvironmentVariable("STEELBLADES_WORKSPACE") is { Length: > 0 } otherWorkspace)
    settings.Workspace = Path.GetFullPath(otherWorkspace);
// Tests with another DISCS folder (e.g. only the NHL 05/06 images for "legacy").
if (Environment.GetEnvironmentVariable("STEELBLADES_SOURCES") is { Length: > 0 } otherSources)
    settings.SourceFolder = Path.GetFullPath(otherSources);
var ws = new Workspace(settings.Workspace);
var log = new ConsoleLog();
var cmd = args.FirstOrDefault() ?? "help";

try
{
    switch (cmd)
    {
        case "inventory":
            return Inventory();
        case "install":
            return Install();
        case "profile":
            return CreateProfile(ParseProfile(args.ElementAtOrDefault(1)), args.Contains("--rebuild"));
        case "check":   // the launcher's start-up check of both profiles, without building or starting anything
            foreach (var pr in new[] { GameProfile.Classic, GameProfile.SteelBlades })
                Console.WriteLine($"{Workspace.ProfileId(pr)}: {ProfileService.Check(ws, pr, settings.SourceFolder)}");
            return 0;
        case "verify":
            return Verify(args.ElementAtOrDefault(1) ?? "base");
        case "launch":
            return Launch(ParseProfile(args.ElementAtOrDefault(1)));
        case "run-hidden":
            return RunHidden(args.ElementAtOrDefault(1) ?? throw new ArgumentException("exe missing"), string.Join(' ', args.Skip(2)));
        case "legacy":
            return Legacy();
        case "roster":
            return Roster(args.ElementAtOrDefault(1));
        case "soundtrack":
            return Soundtrack(args.ElementAtOrDefault(1));
        case "gif-roundtrip":
            // Test of the GIF writer: every picture of a folder written again as GIF into a second folder.
            Directory.CreateDirectory(args[2]);
            foreach (var f in Directory.GetFiles(args[1]))
                File.WriteAllBytes(Path.Combine(args[2], Path.GetFileNameWithoutExtension(f) + ".gif"),
                    SteelBlades.Core.Imaging.Gif.Encode(SteelBlades.Core.Imaging.Picture.Load(File.ReadAllBytes(f))));
            return 0;
        case "ls":
            // Dev tool: the files of a disc image with their sizes. ls <iso>
            using (var image = SteelBlades.Core.Iso.IsoImage.Open(args[1]))
            {
                foreach (var e in image.Entries.OrderBy(e => e.Path)) Console.WriteLine($"{e.Size,12} {e.Path}");
                try
                {
                    using var zip = SteelBlades.Core.Legacy.LegacyImport.OpenGameZip(image, args[1], out var zipStream);
                    using var owner = zipStream;
                    foreach (var e in zip.Entries.OrderBy(e => e.FullName)) Console.WriteLine($"{e.Length,12} zip:{e.FullName}");
                }
                catch (Exception e) when (e is InvalidDataException or FileNotFoundException) { }
            }
            return 0;
        case "extract":
            // Dev tool: one file of a disc image (or of the game zip on it) to a file. extract <iso> <path> <out>
            File.WriteAllBytes(args[3], SteelBlades.Core.Legacy.LegacyImport.GameFile(args[1], args[2])
                ?? throw new FileNotFoundException(args[2]));
            return 0;
        case "hd-ice":
        {
            // Dev tool: only the HD ice of the import. hd-ice <nhl06 iso|-> <nhl07 iso|-> <season> (then builds that season's arena.viv)
            byte[]? Ice(string p) => p == "-" ? null : SteelBlades.Core.Legacy.LegacyImport.GameFile(p, "gamedata/IceTxtrs.big");
            var seasons = new[] { SteelBlades.Core.Legacy.LegacyImport.Rosters.Nhl06, SteelBlades.Core.Legacy.LegacyImport.Rosters.Nhl07 };
            var t = System.Diagnostics.Stopwatch.StartNew();
            Console.WriteLine($"{SteelBlades.Core.Legacy.IceImport.Run(ws, Ice(args[1]), Ice(args[2]), seasons, log)} centre ice pictures, {t.Elapsed.TotalSeconds:0.0} s");
            t.Restart();
            var file = SteelBlades.Core.Legacy.IceImport.Overlay(ws, args[3]);
            Console.WriteLine($"{file?.SourceFile} {t.Elapsed.TotalSeconds:0.0} s");
            return 0;
        }
        case "arena-tex":
        {
            // Dev tool: one texture of arena.viv replaced by a picture of any size.
            // arena-tex <arena.viv> <team_NN.viv> <bank.fsh> <image> <png> <out arena.viv>
            using var arena = SteelBlades.Core.Archives.VivArchive.Open(args[1]);
            var img = SteelBlades.Core.Imaging.Picture.Load(File.ReadAllBytes(args[5]));
            var items = arena.Entries.Select(e =>
            {
                if (!e.Name.Equals(args[2], StringComparison.OrdinalIgnoreCase))
                    return new SteelBlades.Core.Archives.BigfItem(e.Name, e.Size, s => arena.CopyTo(e, s));
                var team = arena.Read(e);
                var inner = SteelBlades.Core.Archives.VivArchive.Parse(team).Select(m =>
                {
                    var raw = team.AsSpan((int)m.Offset, (int)m.Size).ToArray();
                    if (m.Name.Equals(args[3], StringComparison.OrdinalIgnoreCase))
                        raw = SteelBlades.Core.Archives.RefPack.Store(SteelBlades.Core.Archives.Fsh.Resized(SteelBlades.Core.Archives.RefPack.Unwrap(raw), args[4], img));
                    return SteelBlades.Core.Archives.BigfItem.Of(m.Name, raw);
                }).ToList();
                return SteelBlades.Core.Archives.BigfItem.Of(e.Name, SteelBlades.Core.Archives.BigfWriter.ToBytes(inner));
            }).ToList();
            using (var fs = File.Create(args[6])) SteelBlades.Core.Archives.BigfWriter.Write(fs, items);
            return 0;
        }
        case "scoreboard":
            // Dev tool: one score clock design from a disc image. scoreboard <iso> <nhl05|nhl06|nhl07> <dir>
            SteelBlades.Core.Legacy.ScoreboardImport.Write(args[2], f => SteelBlades.Core.Legacy.LegacyImport.GameFile(args[1], f), args[3]);
            return 0;
        case "face-preview":
            // Dev tool: NHL 06/07 faces converted to NHL 2004's layout. face-preview <faces.viv> <dir> <art> ...
            Directory.CreateDirectory(args[2]);
            foreach (var (art, png) in SteelBlades.Core.Legacy.FaceImport.Preview(File.ReadAllBytes(args[1]), args.Skip(3).Select(int.Parse)))
                File.WriteAllBytes(Path.Combine(args[2], $"FACE{art:D4}.png"), png);
            return 0;
        case "mt-wavdir":
            // Dev tool: every EA speech stream (*.asf, NHL 2004's or NHL 06/07's) of a folder as .wav beside it. mt-wavdir <dir>
            foreach (var f in Directory.GetFiles(args[1], "*.asf"))
            {
                var data = File.ReadAllBytes(f);
                var decoded = SteelBlades.Core.Legacy.MicroTalk.Decode(data)
                              ?? (SteelBlades.Core.Legacy.MicroTalk.ToNhl2004(data, out _) is { } v1 ? SteelBlades.Core.Legacy.MicroTalk.Decode(v1) : null);
                if (decoded is not { } d) { Console.WriteLine($"? {Path.GetFileName(f)}"); continue; }
                using var w = new BinaryWriter(File.Create(Path.ChangeExtension(f, ".wav")));
                w.Write("RIFF"u8); w.Write(36 + d.Samples.Length * 2); w.Write("WAVEfmt "u8); w.Write(16); w.Write((short)1); w.Write((short)1);
                w.Write(d.Rate); w.Write(d.Rate * 2); w.Write((short)2); w.Write((short)16); w.Write("data"u8); w.Write(d.Samples.Length * 2);
                foreach (var v in d.Samples) w.Write(v);
            }
            return 0;
        case "mt-repack":
            // Dev tool: an NHL 06 MicroTalk stream in NHL 2004's form (MicroTalk.ToNhl2004). mt-repack <in> <out>
        {
            var repacked = SteelBlades.Core.Legacy.MicroTalk.ToNhl2004(File.ReadAllBytes(args[1]), out int dropped)
                ?? throw new InvalidDataException("not a readable SCHl stream");
            File.WriteAllBytes(args[2], repacked);
            Console.WriteLine($"{repacked.Length} bytes, {dropped} PCM samples dropped");
            return 0;
        }
        case "probe":
            return Probe(ParseProfile(args.ElementAtOrDefault(1)), int.Parse(args.ElementAtOrDefault(2) ?? "30"), args.Contains("--second"));
        default:
            Console.WriteLine("usage: steelblades inventory | install | profile <classic|steelblades> | verify <base|classic|steelblades> | launch <classic|steelblades>");
            return cmd == "help" ? 0 : 2;
    }
}
catch (Exception e) when (e is InvalidOperationException or IOException or InvalidDataException or ArgumentException)
{
    Console.Error.WriteLine("error: " + e.Message);
    return 1;
}

int Inventory()
{
    var inv = SourceInventory.Scan(settings.SourceFolder);
    Console.WriteLine($"Sources in {inv.Folder}:");
    foreach (var f in inv.Files) Console.WriteLine($"  {f.Kind,-15} {Path.GetFileName(f.Path)}  [{f.Detail}]");
    foreach (var p in inv.Problems) Console.WriteLine($"  ! {p}");
    if (inv.Get(SourceKind.RtPatchZip) is not null)
        Console.WriteLine("  note: official 1.04 RTPatch data found, but no applier exists yet (base stays at 1.0 data).");
    Console.WriteLine(inv.CanInstall && inv.HasModernExe ? "Ready to install." : "Not ready.");
    return inv.CanInstall && inv.HasModernExe ? 0 : 1;
}

int Legacy()
{
    var inv = SourceInventory.Scan(settings.SourceFolder);
    foreach (var f in SteelBlades.Core.Legacy.LegacyImport.Sources(inv)) Console.WriteLine($"  {f.Kind,-12} {Path.GetFileName(f.Path)}");
    var n = SteelBlades.Core.Legacy.LegacyImport.EnsureCurrent(ws, inv, log);
    Console.WriteLine($"{n} extra portraits in {SteelBlades.Core.Legacy.LegacyImport.Dir(ws)}");
    return 0;
}

int Install()
{
    var inv = SourceInventory.Scan(settings.SourceFolder);
    if (ws.HasBase)
    {
        Console.WriteLine(BaseInstaller.CompletePostInstall(ws, log) ? "base completed" : "base is already complete");
        return 0;
    }
    if (!inv.CanInstall) { foreach (var p in inv.Problems) Console.Error.WriteLine("! " + p); return 1; }
    Console.WriteLine($"Installing base into {ws.BaseDir}");
    BaseInstaller.Install(inv.Get(SourceKind.Disc1Iso)!.Path, inv.Get(SourceKind.Disc2Iso)!.Path, ws, log);
    return 0;
}

int CreateProfile(GameProfile profile, bool rebuild)
{
    if (rebuild) ProfileService.Rebuild(ws, settings, profile, log);
    else ProfileBuilder.Build(ws, profile, ProfileService.PickExe(settings), ProfileOverlay.Build(ws, profile, settings.SourceFolder), log);
    return 0;
}

int Verify(string which)
{
    var (dir, manifestPath) = which == "base"
        ? (ws.BaseDir, ws.BaseManifest)
        : (ws.ProfileGameDir(ParseProfile(which)), ws.ProfileManifest(ParseProfile(which)));
    var diffs = Manifest.Load(manifestPath).Verify(dir);
    foreach (var d in diffs) Console.WriteLine($"  {d.Problem,-20} {d.Path}");
    Console.WriteLine(diffs.Count == 0 ? $"{which}: unchanged" : $"{which}: {diffs.Count} differences");
    return diffs.Count == 0 ? 0 : 1;
}

int Launch(GameProfile profile)
{
    ProfileService.EnsureReady(ws, settings, profile, log);
    GameSettings.Load(ws.Root).WriteIni(ws.ProfileGameDir(profile));
    var p = GameRunner.Start(ws.ProfileGameDir(profile), settings.Serial);
    Console.WriteLine($"started pid {p.Id}, registry: {GameRegistry.UserGameKeyPath}");
    var r = GameRunner.Wait(p);
    Console.WriteLine($"exit code {r.ExitCode} (0x{r.ExitCode:X8}) after {r.Runtime.TotalSeconds:F1}s");
    return 0;
}

// --second: a second, simultaneous test instance (network tests on one PC) with its own saves and log.
// Test saves per roster season too (like the player's, see LegacyImport.SavesFolderName).
string RosterSuffix()
{
    var r = SteelBlades.Core.Legacy.LegacyImport.SelectedRoster(ws);
    return r == SteelBlades.Core.Legacy.LegacyImport.Rosters.Original ? "" : "-" + r;
}

// soundtrack [2004|2005|2006|2007|all]: lists the EA Trax soundtracks and their songs, or picks one (applies at the next start).
// roster [season]: lists the seasons (* = picked) or picks one for both games (profiles rebuild at the next start).
int Roster(string? season)
{
    foreach (var problem in SteelBlades.Core.Legacy.UserRosters.Refresh(ws, settings.SourceFolder, log)) Console.WriteLine("! " + problem);
    var available = SteelBlades.Core.Legacy.LegacyImport.AvailableRosters(ws);
    if (season is not null)
    {
        if (!available.Contains(season)) throw new ArgumentException($"season '{season}' not available ({string.Join(", ", available)})");
        SteelBlades.Core.Legacy.LegacyImport.SelectRoster(ws, season);
    }
    var picked = SteelBlades.Core.Legacy.LegacyImport.SelectedRoster(ws);
    foreach (var r in available)
        Console.WriteLine($"{(r == picked ? "*" : " ")} {r}" + (SteelBlades.Core.Legacy.UserRosters.Get(ws, r) is { } own
            ? $"  [{own.Label}: {own.Players} players, {own.Matched} with Steel Blades pictures, looks {own.LooksSeason ?? "2003-04"}]" : ""));
    // self-check: the TDB writer gives NHL 2004's database back unchanged
    var db = File.ReadAllBytes(Path.Combine(ws.BaseDir, "db", "db.viv"));
    var tdb = SteelBlades.Core.Legacy.LegacyImport.TdbBytes(db, "nhl2004PC.tdb");
    Console.WriteLine("tdb round trip: " + (SteelBlades.Core.Data.TdbFile.Parse(tdb).ToBytes().AsSpan().SequenceEqual(tdb) ? "identical" : "DIFFERENT"));
    return 0;
}

int Soundtrack(string? choice)
{
    var available = SteelBlades.Core.Legacy.MusicImport.Available(ws);
    if (choice is not null)
    {
        if (!available.Contains(choice)) throw new ArgumentException($"soundtrack '{choice}' not available ({string.Join(", ", available)})");
        SteelBlades.Core.Legacy.MusicImport.Select(ws, choice);
    }
    var picked = SteelBlades.Core.Legacy.MusicImport.Selected(ws);
    var songs = SteelBlades.Core.Legacy.MusicImport.Songs(ws);
    foreach (var t in available) Console.WriteLine($"{(t == picked ? "*" : " ")} {t} ({(t == "all" ? songs.Count + 10 : t == "2004" ? 10 : songs.Count(s => s.Game == t))} songs)");
    foreach (var s in songs) Console.WriteLine($"    {s.Id}  {s.Artist} - {s.Title} ({s.Album})");
    return 0;
}

int Probe(GameProfile profile, int seconds, bool second = false)
{
    // The launcher's start path: bring the profile up to date, write the player's settings.
    Console.WriteLine($"profile {Workspace.ProfileId(profile)}: {ProfileService.Check(ws, profile, settings.SourceFolder)}");
    // STEELBLADES_PROBE_KEEP=1: the profile as it is (a test put a changed file into it).
    if (Environment.GetEnvironmentVariable("STEELBLADES_PROBE_KEEP") == "1") Console.WriteLine("profile kept as it is (test)");
    else ProfileService.EnsureReady(ws, settings, profile, log, playerSaves: false);
    var gameDir = ws.ProfileGameDir(profile);
    var display = GameSettings.Load(ws.Root);
    // STEELBLADES_PROBE_DISPLAY=<width>x<height>[,window]: a test resolution without touching the
    // player's launcher.json (0x0 = monitor size).
    var probeDisplay = Environment.GetEnvironmentVariable("STEELBLADES_PROBE_DISPLAY");
    if (!string.IsNullOrEmpty(probeDisplay))
    {
        var parts = probeDisplay.Split(',');
        var size = parts[0].Split('x');
        display.Width = int.Parse(size[0], System.Globalization.CultureInfo.InvariantCulture);
        display.Height = int.Parse(size[1], System.Globalization.CultureInfo.InvariantCulture);
        display.Fullscreen = !(parts.Length > 1 && parts[1] == "window");
        Console.WriteLine($"test display {display.Width}x{display.Height}, {(display.Fullscreen ? "fullscreen" : "window")}");
    }
    // STEELBLADES_PROBE_SKIPINTROS=0|1: the launcher's "Skip intros" for this test only.
    var probeSkip = Environment.GetEnvironmentVariable("STEELBLADES_PROBE_SKIPINTROS");
    if (probeSkip is "0" or "1")
    {
        display.SkipIntros = probeSkip == "1";
        Console.WriteLine($"test skip intros {(display.SkipIntros ? "on" : "off")}");
    }
    display.WriteIni(gameDir);
    GameRegistry.Apply(gameDir, settings.Serial);
    Directory.CreateDirectory(ws.LogsDir);
    var logPath = Path.Combine(ws.LogsDir, $"probe-{DateTime.Now:yyyyMMdd-HHmmss}{(second ? "-2" : "")}.txt");
    using var report = new StreamWriter(logPath);
    void Out(string line) { Console.WriteLine(line); report.WriteLine(line); }

    // Tests are invisible and silent: the player may be using this PC with a headset.
    Environment.SetEnvironmentVariable("STEELBLADES_MUTE", "1");
    // STEELBLADES_PROBE_DOCUMENTS: a separate saves folder for one test run (fresh state), or "player".
    var probeDocs = Environment.GetEnvironmentVariable("STEELBLADES_PROBE_DOCUMENTS");
    // "player": no override, the game picks the player's folder itself (checks d3d8's own choice).
    Environment.SetEnvironmentVariable("STEELBLADES_DOCUMENTS",
        probeDocs == "player" ? null
        : !string.IsNullOrEmpty(probeDocs) ? probeDocs
            : ws.SavesDir(profile, test: true) + RosterSuffix() + (second ? "2" : ""));
    if (second) Environment.SetEnvironmentVariable("STEELBLADES_INSTANCE", "2");
    if (Environment.GetEnvironmentVariable("STEELBLADES_DOCUMENTS") is { Length: > 0 } testSaves)
    {
        ExhibitionRoster.Refresh(testSaves, gameDir);
        SteelBlades.Core.Legacy.UserRosters.PrepareExhibition(ws, profile, testSaves, log);
    }
    // Network sockets of a test stay on 127.0.0.1: no port is opened and no firewall prompt appears.
    Environment.SetEnvironmentVariable("STEELBLADES_NET_LOOPBACK", "1");
    using var run = HiddenDesktopRun.Start(Path.Combine(gameDir, "nhl2004.exe"), gameDir);
    Out($"probe {Workspace.ProfileId(profile)}: pid {run.Process.Id} on hidden desktop {run.DesktopName}");
    var sw = System.Diagnostics.Stopwatch.StartNew();
    while (sw.Elapsed.TotalSeconds < seconds && !run.HasExited)
    {
        Thread.Sleep(2000);
        if (run.HasExited) break;
        run.Process.Refresh();
        Out($"t={sw.Elapsed.TotalSeconds:F0}s ws={run.Process.WorkingSet64 / 1048576}MB cpu={run.Process.TotalProcessorTime.TotalSeconds:F1}s threads={run.Process.Threads.Count}");
    }
    if (run.WaitForExit(0) is { } exitCode)
    {
        Out($"exited with code {exitCode} (0x{exitCode:X8}) after {sw.Elapsed.TotalSeconds:F1}s");
        return 0;
    }
    Out("windows:");
    report.Write(run.DescribeWindows()); Console.Write(run.DescribeWindows());
    // A hung game never answers the screenshot request (PrintWindow): wait 10 s at most, then go on
    // to the stack samples, which show where it hangs.
    var capture = Task.Run(() => run.CaptureWindows(Path.ChangeExtension(logPath, null)));
    try
    {
        if (capture.Wait(TimeSpan.FromSeconds(10)))
            foreach (var shot in capture.Result) Out($"  captured {shot}");
        else
            Out("HUNG: the game window does not answer (no screenshot within 10 s)");
    }
    catch (AggregateException e) when (e.InnerException is System.ComponentModel.Win32Exception or IOException)
    {
        Out("  capture failed: " + e.InnerException!.Message);
    }
    var modules = StackSampler.Modules(run.Process.Id);
    Out("modules:");
    foreach (var m in modules) Out($"  {m.Base:X8} {m.Size:X8} {m.Name}");
    for (int i = 0; i < 3; i++)
    {
        Out($"stacks (sample {i + 1}):");
        var text = StackSampler.Describe(StackSampler.Sample(run.Process.Id, modules), modules);
        report.Write(text);
        Thread.Sleep(500);
    }
    Out($"report: {logPath}");
    return 0;
}

int RunHidden(string exe, string arguments)
{
    exe = Path.GetFullPath(exe);
    Environment.SetEnvironmentVariable("STEELBLADES_MUTE", "1");
    using var run = HiddenDesktopRun.Start(exe, Path.GetDirectoryName(exe)!, arguments);
    if (run.WaitForExit(60_000) is not { } code) { Console.Write(run.DescribeWindows()); Console.WriteLine("timeout"); return 1; }
    Console.WriteLine($"exit code {code}");
    return code;
}

static GameProfile ParseProfile(string? s) => s?.ToLowerInvariant() switch
{
    "classic" => GameProfile.Classic,
    "steelblades" => GameProfile.SteelBlades,
    _ => throw new ArgumentException("profile must be 'classic' or 'steelblades'"),
};

static string FindRepoRoot()
{
    for (var d = new DirectoryInfo(Environment.CurrentDirectory); d is not null; d = d.Parent)
        if (File.Exists(Path.Combine(d.FullName, "SteelBlades.slnx")) || File.Exists(Path.Combine(d.FullName, "vision.txt")))
            return d.FullName;
    return Environment.CurrentDirectory;
}

/// <summary>Synchronous progress output (Progress&lt;T&gt; posts asynchronously and can drop lines at exit).</summary>
sealed class ConsoleLog : IProgress<string>
{
    public void Report(string value) => Console.WriteLine("  " + value);
}
