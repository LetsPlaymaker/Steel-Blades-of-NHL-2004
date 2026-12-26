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

var root = FindRepoRoot();
var settings = LocalSettings.Load(root);
// Tests of a release package: its workspace instead of the repository's (work\).
if (Environment.GetEnvironmentVariable("STEELBLADES_WORKSPACE") is { Length: > 0 } otherWorkspace)
    settings.Workspace = Path.GetFullPath(otherWorkspace);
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
        case "verify":
            return Verify(args.ElementAtOrDefault(1) ?? "base");
        case "launch":
            return Launch(ParseProfile(args.ElementAtOrDefault(1)));
        case "run-hidden":
            return RunHidden(args.ElementAtOrDefault(1) ?? throw new ArgumentException("exe missing"), string.Join(' ', args.Skip(2)));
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
int Probe(GameProfile profile, int seconds, bool second = false)
{
    // The launcher's start path: bring the profile up to date, write the player's settings.
    Console.WriteLine($"profile {Workspace.ProfileId(profile)}: {ProfileService.Check(ws, profile, settings.SourceFolder)}");
    ProfileService.EnsureReady(ws, settings, profile, log);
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
    display.WriteIni(gameDir);
    GameRegistry.Apply(gameDir, settings.Serial);
    Directory.CreateDirectory(ws.LogsDir);
    var logPath = Path.Combine(ws.LogsDir, $"probe-{DateTime.Now:yyyyMMdd-HHmmss}{(second ? "-2" : "")}.txt");
    using var report = new StreamWriter(logPath);
    void Out(string line) { Console.WriteLine(line); report.WriteLine(line); }

    // Tests are invisible and silent: the player may be using this PC with a headset.
    Environment.SetEnvironmentVariable("STEELBLADES_MUTE", "1");
    // STEELBLADES_PROBE_DOCUMENTS: a separate saves folder for one test run (fresh state).
    var probeDocs = Environment.GetEnvironmentVariable("STEELBLADES_PROBE_DOCUMENTS");
    Environment.SetEnvironmentVariable("STEELBLADES_DOCUMENTS",
        !string.IsNullOrEmpty(probeDocs) ? probeDocs : ws.SavesDir(profile, test: true) + (second ? "2" : ""));
    if (second) Environment.SetEnvironmentVariable("STEELBLADES_INSTANCE", "2");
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
