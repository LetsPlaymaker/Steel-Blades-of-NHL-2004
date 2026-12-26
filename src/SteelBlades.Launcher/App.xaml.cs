using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SteelBlades.Launcher;

public partial class App : Application
{
    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        // Test mode: --render <png> [--setup] [--advanced] [--width w --height h] lays the window out and
        // writes it as a picture without ever showing it (tests stay invisible).
        // Test mode: --build-test <log> builds the game from DISCS without a window (release check).
        int bt = Array.IndexOf(e.Args, "--build-test");
        if (bt >= 0 && bt + 1 < e.Args.Length)
        {
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            Shutdown(BuildTest(e.Args[bt + 1]));
            return;
        }
        int at = Array.IndexOf(e.Args, "--render");
        if (at >= 0 && at + 1 < e.Args.Length)
        {
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            int code = 0;
            try
            {
                Render(e.Args[at + 1], e.Args.Contains("--setup"), e.Args.Contains("--advanced"), Arg(e.Args, "--width", 1180), Arg(e.Args, "--height", 720),
                    e.Args.Contains("--en") ? "en" : e.Args.Contains("--de") ? "de" : null);
            }
            catch (Exception ex)
            {
                File.WriteAllText(e.Args[at + 1] + ".error.txt", ex.ToString());
                code = 1;
            }
            Shutdown(code);
            return;
        }
        var window = new MainWindow();
        MainWindow = window;
        window.Show();
    }

    private static int Arg(string[] args, string name, int fallback)
    {
        int i = Array.IndexOf(args, name);
        return i >= 0 && i + 1 < args.Length && int.TryParse(args[i + 1], out var v) ? v : fallback;
    }

    private static int BuildTest(string logPath)
    {
        using var log = new StreamWriter(logPath) { AutoFlush = true };
        try
        {
            var root = AppContext.BaseDirectory;
            var settings = SteelBlades.Core.LocalSettings.Load(root);
            var ws = new SteelBlades.Core.Install.Workspace(settings.Workspace);
            var inv = SteelBlades.Core.Sources.SourceInventory.Scan(settings.SourceFolder);
            foreach (var f in inv.Files) log.WriteLine($"found {f.Kind}: {Path.GetFileName(f.Path)}");
            foreach (var p in inv.Problems) log.WriteLine("problem: " + p);
            if (!inv.CanInstall || !inv.HasModernExe) return 2;
            SteelBlades.Launcher.MainWindow.Build(ws, settings, inv, new SyncLog(log));
            foreach (var profile in new[] { SteelBlades.Core.Install.GameProfile.Classic, SteelBlades.Core.Install.GameProfile.SteelBlades })
                log.WriteLine($"{profile}: {SteelBlades.Core.Install.ProfileService.Check(ws, profile, settings.SourceFolder)}");
            return 0;
        }
        catch (Exception ex)
        {
            log.WriteLine(ex.ToString());
            return 1;
        }
    }

    private sealed class SyncLog(StreamWriter w) : IProgress<string>
    {
        public void Report(string value) => w.WriteLine(value);
    }

    private static void Render(string png, bool setup, bool advanced, int width, int height, string? language)
    {
        var window = new MainWindow(renderOnly: true, language);
        if (setup) window.ShowSetupForTest();
        if (advanced) window.ShowSteelBladesAdvancedForTest();
        var root = (FrameworkElement)window.Content;
        window.Content = null;
        var host = new System.Windows.Controls.Border { Background = window.Background, Child = root };
        host.Measure(new Size(width, height));
        host.Arrange(new Rect(0, 0, width, height));
        host.UpdateLayout();
        var bmp = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        bmp.Render(host);
        var enc = new PngBitmapEncoder();
        enc.Frames.Add(BitmapFrame.Create(bmp));
        using var fs = File.Create(png);
        enc.Save(fs);
    }
}
