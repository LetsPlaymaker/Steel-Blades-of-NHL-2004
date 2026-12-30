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
        // Test mode: --render <png> [--setup] [--advanced] [--classic] [--scroll-end] [--width w --height h] lays the window out and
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
                Render(e.Args[at + 1], e.Args.Contains("--setup"), e.Args.Contains("--advanced"), e.Args.Contains("--classic"), Arg(e.Args, "--width", 1180), Arg(e.Args, "--height", 720),
                    e.Args.Contains("--en") ? "en" : e.Args.Contains("--de") ? "de" : null, e.Args.Contains("--scroll-end"));
            }
            catch (Exception ex)
            {
                File.WriteAllText(e.Args[at + 1] + ".error.txt", ex.ToString());
                code = 1;
            }
            Shutdown(code);
            return;
        }
        // An error the launcher does not handle: written next to it and shown, instead of the window just vanishing.
        DispatcherUnhandledException += (_, a) =>
        {
            a.Handled = true;
            ReportCrash(a.Exception);
        };
        AppDomain.CurrentDomain.UnhandledException += (_, a) => ReportCrash(a.ExceptionObject as Exception);
        MainWindow window;
        try { window = new MainWindow(); }
        catch (Exception ex)
        {
            ReportCrash(ex);
            return;
        }
        MainWindow = window;
        window.Show();
    }

    private int _crashed;

    private void ReportCrash(Exception? ex)
    {
        if (Interlocked.Exchange(ref _crashed, 1) != 0) return;
        var file = Path.Combine(AppContext.BaseDirectory, "SteelBlades-error.txt");
        try { File.WriteAllText(file, $"Steel Blades {typeof(App).Assembly.GetName().Version} {DateTime.Now:yyyy-MM-dd HH:mm:ss}\r\n{ex}"); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        bool de = System.Globalization.CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "de";
        MessageBox.Show(de
                ? $"Der Launcher ist auf einen Fehler gestoßen und wird beendet:\n\n{ex?.Message}\n\nEinzelheiten stehen in {file} – bitte bei einer Fehlermeldung mitschicken."
                : $"The launcher hit an error and will close:\n\n{ex?.Message}\n\nDetails are in {file} – please attach it to a bug report.",
            "Steel Blades", MessageBoxButton.OK, MessageBoxImage.Error);
        Shutdown(1);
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

    private static void Render(string png, bool setup, bool advanced, bool classic, int width, int height, string? language, bool scrollEnd)
    {
        var window = new MainWindow(renderOnly: true, language);
        if (setup) window.ShowSetupForTest();
        if (advanced) window.ShowSteelBladesAdvancedForTest();
        if (classic) window.ShowClassicAdvancedForTest();
        var root = (FrameworkElement)window.Content;
        window.Content = null;
        var host = new System.Windows.Controls.Border { Background = window.Background, Child = root };
        host.Measure(new Size(width, height));
        host.Arrange(new Rect(0, 0, width, height));
        host.UpdateLayout();
        if (scrollEnd)
        {
            window.ScrollSettingsToEndForTest();
            host.UpdateLayout();
        }
        var bmp = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        bmp.Render(host);
        var enc = new PngBitmapEncoder();
        enc.Frames.Add(BitmapFrame.Create(bmp));
        using var fs = File.Create(png);
        enc.Save(fs);
    }
}
