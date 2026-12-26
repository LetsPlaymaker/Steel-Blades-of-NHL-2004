using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using SteelBlades.Core;
using SteelBlades.Core.Game;
using SteelBlades.Core.Install;
using SteelBlades.Core.Sources;
using static SteelBlades.Launcher.Loc;

namespace SteelBlades.Launcher;

public partial class MainWindow : Window
{
    private readonly string _root;
    private LocalSettings _local;
    private Workspace _ws;
    private readonly GameSettings _game;
    private readonly List<(int W, int H)> _resolutions;
    private readonly (int W, int H) _monitor;
    private static readonly int[] FpsChoices = [0, 60, 120, 144, 165, 240];
    private bool _loading = true;
    private bool _busy;
    private Process? _running;
    private GameProfile _runningProfile = GameProfile.Classic;
    private FileSystemWatcher? _discsWatcher;

    public MainWindow() : this(renderOnly: false) { }

    public MainWindow(bool renderOnly, string? language = null)
    {
        InitializeComponent();
        _root = FindRoot();
        _local = LocalSettings.Load(_root);
        _ws = new Workspace(_local.Workspace);
        _game = GameSettings.Load(_ws.Root);
        _monitor = DisplayModes.Current();
        _resolutions = DisplayModes.List();

        // The language: the player's choice, or on the first start the system's.
        var lang = language ?? Resolve(_game.Language);
        Loc.I.English = lang == "en";
        if (!renderOnly && _game.Language != lang)
        {
            _game.Language = lang;
            TrySave();
        }
        MarkFlags();

        // The folder for the player's game files (a release: DISCS next to SteelBlades.exe).
        try { Directory.CreateDirectory(_local.SourceFolder); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }

        ModeBox.SelectedIndex = _game.Fullscreen ? 0 : 1;
        AspectBox.SelectedIndex = _game.Widescreen ? 0 : 1;
        VSyncBox.IsChecked = _game.VSync;
        PadBox.IsChecked = _game.XInputBridge;
        SkipIntroBox.IsChecked = _game.SkipIntros;
        FillTexts();
        _loading = false;

        DiscsPath.Text = _local.SourceFolder;
        SerialBox.Text = _local.Serial ?? "";
        RefreshState();
        if (!renderOnly)
        {
            if (!_ws.HasBase || string.IsNullOrWhiteSpace(_local.Serial)) ShowSetup(canGoBack: false);
            _running = FindRunningGame();
            if (_running is not null) _ = WatchGame(_running);
        }
    }

    [DllImport("user32.dll")]
    private static extern bool AllowSetForegroundWindow(int processId);

    internal void ShowSetupForTest() => ShowSetup(canGoBack: _ws.HasBase);

    // ------------------------------------------------------------------ language

    private void FlagDe_Click(object sender, RoutedEventArgs e) => SetLanguage(english: false);

    private void FlagEn_Click(object sender, RoutedEventArgs e) => SetLanguage(english: true);

    private void SetLanguage(bool english)
    {
        if (Loc.I.English == english) return;
        Loc.I.English = english;
        _game.Language = english ? "en" : "de";
        TrySave();
        MarkFlags();
        _loading = true;
        FillTexts();
        // A combo box shows its selected item's text from the moment it was chosen: choose again.
        foreach (var box in new[] { ModeBox, AspectBox, FightCameraBox, TempoBox, FightsBox, FightAiBox, FightPenaltyBox, PenaltiesBox, TieBreakBox })
        {
            int at = box.SelectedIndex;
            box.SelectedIndex = -1;
            box.SelectedIndex = at;
        }
        _loading = false;
        Status("");
        RefreshState();
        if (SetupArea.Visibility == Visibility.Visible)
        {
            InstallButton.Content = _ws.HasBase ? L("ÜBERNEHMEN", "APPLY") : L("SPIEL BAUEN", "BUILD THE GAME");
            ScanSources();
        }
    }

    private void MarkFlags()
    {
        FlagDe.Tag = Loc.I.English ? "off" : "on";
        FlagEn.Tag = Loc.I.English ? "on" : "off";
    }

    /// <summary>The texts set from code (lists, summaries) in the current language.</summary>
    private void FillTexts()
    {
        FillResolutions();
        FpsBox.Items.Clear();
        foreach (var f in FpsChoices) FpsBox.Items.Add(f == 0 ? L("Keine Begrenzung", "No limit") : $"{f} fps");
        FpsBox.SelectedIndex = Math.Max(0, Array.IndexOf(FpsChoices, _game.FpsLimit));
        FillSteelBlades();
        UpdateSummary();
    }

    private void TrySave()
    {
        try { _game.Save(_ws.Root); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }

    // ------------------------------------------------------------------ state

    private static string FindRoot()
    {
        // A release package (DISCS next to SteelBlades.exe) is its own root.
        if (Directory.Exists(Path.Combine(AppContext.BaseDirectory, LocalSettings.DiscsFolder))) return AppContext.BaseDirectory;
        foreach (var start in new[] { AppContext.BaseDirectory, Environment.CurrentDirectory })
            for (var d = new DirectoryInfo(start); d is not null; d = d.Parent)
                if (File.Exists(Path.Combine(d.FullName, LocalSettings.FileName)) || File.Exists(Path.Combine(d.FullName, "SteelBlades.slnx")))
                    return d.FullName;
        return AppContext.BaseDirectory;
    }

    private void RefreshState()
    {
        PlayClassic.IsEnabled = PlaySteelBlades.IsEnabled = PlayClassicAdv.IsEnabled = PlaySteelBladesAdv.IsEnabled = !_busy && _running is null;
        if (_running is not null)
        {
            SetState(_runningProfile, L("Läuft", "Running"), "Warn");
            return;
        }
        if (_busy) return;
        foreach (var profile in new[] { GameProfile.Classic, GameProfile.SteelBlades })
        {
            try
            {
                switch (ProfileService.Check(_ws, profile, _local.SourceFolder))
                {
                    case ProfileState.NoBase:
                        SetState(profile, L("Noch nicht gebaut", "Not built yet"), "Warn");
                        break;
                    case ProfileState.Missing:
                        SetState(profile, L("Bereit (wird beim ersten Start angelegt)", "Ready (set up at the first start)"), "Good");
                        break;
                    case ProfileState.Outdated:
                        SetState(profile, L("Bereit (Aktualisierung beim Start)", "Ready (updated at the start)"), "Good");
                        break;
                    default:
                        SetState(profile, L("Bereit", "Ready"), "Good");
                        break;
                }
            }
            catch (Exception e) when (e is IOException or InvalidOperationException or InvalidDataException or UnauthorizedAccessException)
            {
                SetState(profile, L("Fehler: ", "Error: ") + e.Message, "Blood");
            }
        }
    }

    private void SetState(GameProfile profile, string text, string brush)
    {
        var (label, dot) = profile == GameProfile.SteelBlades ? (SteelBladesState, SteelBladesDot) : (ClassicState, ClassicDot);
        label.Text = text;
        dot.Fill = (Brush)FindResource(brush);
    }

    private static string GameName(GameProfile profile) => profile == GameProfile.SteelBlades ? "Steel Blades of NHL 04" : "NHL 04 Classic";

    private void Status(string text) => StatusText.Text = text;

    private void UpdateSummary()
    {
        var (w, h) = _game.Width > 0 ? (_game.Width, _game.Height) : _monitor;
        var parts = new List<string> { _game.Fullscreen ? L("Vollbild", "Fullscreen") : L("Fenster", "Window") };
        if (_game.Width > 0 || _game.Fullscreen) parts.Add($"{w} × {h}");
        parts.Add(_game.Widescreen ? L("Breitbild", "Widescreen") : "4:3");
        parts.Add(_game.FpsLimit > 0 ? $"{_game.FpsLimit} fps" : _game.VSync ? "VSync" : L("ohne Begrenzung", "no limit"));
        if (_game.SkipIntros) parts.Add(L("ohne Intros", "no intros"));
        SummaryDisplay.Text = string.Join(" · ", parts);
        SummaryInput.Text = _game.XInputBridge
            ? L("Tastatur, Gamepads (Xbox, PlayStation)", "Keyboard, gamepads (Xbox, PlayStation)")
            : L("Tastatur, Controller über DirectInput", "Keyboard, controllers through DirectInput");
        SummarySaves.Text = _ws.SavesDir(GameProfile.Classic);
    }

    // ------------------------------------------------------------------ settings

    private void FillResolutions()
    {
        ResolutionBox.Items.Clear();
        ResolutionBox.Items.Add(L($"Automatisch (Bildschirm: {_monitor.W} × {_monitor.H})", $"Automatic (screen: {_monitor.W} × {_monitor.H})"));
        foreach (var (w, h) in _resolutions) ResolutionBox.Items.Add($"{w} × {h}");
        int at = _resolutions.IndexOf((_game.Width, _game.Height));
        ResolutionBox.SelectedIndex = _game.Width > 0 && at >= 0 ? at + 1 : 0;
    }

    private void Setting_Changed(object sender, RoutedEventArgs e)
    {
        if (_loading) return;
        _game.Fullscreen = ModeBox.SelectedIndex != 1;
        _game.Widescreen = AspectBox.SelectedIndex != 1;
        _game.VSync = VSyncBox.IsChecked == true;
        _game.XInputBridge = PadBox.IsChecked == true;
        _game.SkipIntros = SkipIntroBox.IsChecked == true;
        if (ResolutionBox.SelectedIndex <= 0) (_game.Width, _game.Height) = (0, 0);
        else (_game.Width, _game.Height) = _resolutions[ResolutionBox.SelectedIndex - 1];
        _game.FpsLimit = FpsChoices[Math.Max(0, FpsBox.SelectedIndex)];
        UpdateSummary();
        SaveSettings();
    }

    // ------------------------------------------------------------------ advanced

    private void ClassicAdvanced_Click(object sender, RoutedEventArgs e) => ShowAdvanced(ClassicAdvanced);

    private void SteelBladesAdvanced_Click(object sender, RoutedEventArgs e) => ShowAdvanced(SteelBladesAdvanced);

    private void AdvancedBack_Click(object sender, RoutedEventArgs e) => ShowAdvanced(null);

    private void ShowAdvanced(Border? page)
    {
        GameCards.Visibility = page is null ? Visibility.Visible : Visibility.Collapsed;
        ClassicAdvanced.Visibility = page == ClassicAdvanced ? Visibility.Visible : Visibility.Collapsed;
        SteelBladesAdvanced.Visibility = page == SteelBladesAdvanced ? Visibility.Visible : Visibility.Collapsed;
    }

    internal void ShowSteelBladesAdvancedForTest() => ShowAdvanced(SteelBladesAdvanced);

    private static readonly (string Id, string De, string En, string Rgb)[] ArrowColors =
    [
        ("red", "Rot (Original)", "Red (original)", "#E11C1C"),
        ("yellow", "Gelb", "Yellow", "#FFD628"),
        ("green", "Grün", "Green", "#28C846"),
        ("blue", "Blau", "Blue", "#286EFF"),
        ("black", "Schwarz", "Black", "#121212"),
    ];

    private static readonly (int Percent, string De, string En)[] ScoreboardChoices =
    [
        (100, "Normal (100 %)", "Normal (100 %)"),
        (75, "Leicht durchsichtig (75 %)", "Slightly see-through (75 %)"),
        (55, "Durchsichtig (55 %)", "See-through (55 %)"),
        (35, "Sehr durchsichtig (35 %)", "Very see-through (35 %)"),
    ];

    private void FillSteelBlades()
    {
        ArrowColorPanel.Children.Clear();
        foreach (var (id, de, en, rgb) in ArrowColors)
        {
            var swatch = new System.Windows.Shapes.Rectangle
            {
                Width = 16, Height = 16, RadiusX = 3, RadiusY = 3, Margin = new Thickness(0, 0, 8, 0),
                Fill = new SolidColorBrush((Color)ColorConverter.ConvertFromString(rgb)),
                Stroke = new SolidColorBrush(Color.FromRgb(0x8E, 0xC5, 0xF0)), StrokeThickness = id == "black" ? 1 : 0,
            };
            var content = new StackPanel { Orientation = Orientation.Horizontal };
            content.Children.Add(swatch);
            content.Children.Add(new TextBlock { Text = L(de, en), VerticalAlignment = VerticalAlignment.Center });
            var button = new Button { Content = content, Tag = id, Style = (Style)FindResource("FlatButton"), Margin = new Thickness(0, 0, 8, 8) };
            button.Click += ArrowColor_Click;
            ArrowColorPanel.Children.Add(button);
        }
        MarkArrowColor();
        ScoreboardBox.Items.Clear();
        foreach (var (_, de, en) in ScoreboardChoices) ScoreboardBox.Items.Add(L(de, en));
        int at = Array.FindIndex(ScoreboardChoices, c => c.Percent == _game.ScoreboardOpacity);
        ScoreboardBox.SelectedIndex = at >= 0 ? at : 2;
        FightCameraBox.SelectedIndex = _game.FightCamera == "nhl" ? 1 : 0;
        TempoBox.SelectedIndex = Math.Clamp(_game.Tempo, 0, 2);
        FightsBox.SelectedIndex = Math.Clamp(_game.Fights, 0, 3);
        int ai = Array.IndexOf(FightAiChoices, _game.FightAi);
        FightAiBox.SelectedIndex = ai >= 0 ? ai : 1;
        FightPenaltyBox.SelectedIndex = Math.Clamp(_game.FightPenalty, 0, 2);
        PeriodBox.Items.Clear();
        foreach (var m in PeriodChoices) PeriodBox.Items.Add(L($"{m} Minuten", $"{m} minutes"));
        int p = Array.IndexOf(PeriodChoices, _game.PeriodMinutes);
        PeriodBox.SelectedIndex = p >= 0 ? p : 0;
        int pen = Array.IndexOf(PenaltyChoices, _game.Penalties);
        PenaltiesBox.SelectedIndex = pen >= 0 ? pen : 1;
        TieBreakBox.SelectedIndex = Math.Clamp(_game.TieBreak, 0, 5);
        OffsideBox.IsChecked = _game.Offside;
        IcingBox.IsChecked = _game.Icing;
    }

    private static readonly int[] FightAiChoices = [1, 3, 5, 7];
    private static readonly int[] PeriodChoices = [5, 8, 10, 15, 20];
    private static readonly int[] PenaltyChoices = [0, 1, 3, 5];

    private void MarkArrowColor()
    {
        foreach (Button b in ArrowColorPanel.Children)
        {
            bool on = (string)b.Tag == _game.ArrowColor;
            b.BorderBrush = on ? (Brush)FindResource("Ice") : new SolidColorBrush(Color.FromRgb(0x34, 0x49, 0x6A));
            b.BorderThickness = new Thickness(on ? 2 : 1);
        }
    }

    private void ArrowColor_Click(object sender, RoutedEventArgs e)
    {
        _game.ArrowColor = (string)((Button)sender).Tag;
        MarkArrowColor();
        SaveSettings();
    }

    private void SteelBladesSetting_Changed(object sender, RoutedEventArgs e)
    {
        if (_loading) return;
        _game.ScoreboardOpacity = ScoreboardChoices[Math.Max(0, ScoreboardBox.SelectedIndex)].Percent;
        _game.FightCamera = GameSettings.FightCameras[Math.Clamp(FightCameraBox.SelectedIndex, 0, 1)];
        _game.Tempo = Math.Max(0, TempoBox.SelectedIndex);
        _game.Fights = Math.Max(0, FightsBox.SelectedIndex);
        _game.FightAi = FightAiChoices[Math.Max(0, FightAiBox.SelectedIndex)];
        _game.FightPenalty = Math.Max(0, FightPenaltyBox.SelectedIndex);
        _game.PeriodMinutes = PeriodChoices[Math.Max(0, PeriodBox.SelectedIndex)];
        _game.Penalties = PenaltyChoices[Math.Max(0, PenaltiesBox.SelectedIndex)];
        _game.TieBreak = Math.Max(0, TieBreakBox.SelectedIndex);
        _game.Offside = OffsideBox.IsChecked == true;
        _game.Icing = IcingBox.IsChecked == true;
        SaveSettings();
    }

    private void SaveSettings()
    {
        try
        {
            _game.Save(_ws.Root);
            Status(L("Einstellungen gespeichert. Sie gelten ab dem nächsten Spielstart.", "Settings saved. They apply from the next start."));
        }
        catch (IOException ex)
        {
            Status(L("Einstellungen konnten nicht gespeichert werden: ", "Settings could not be saved: ") + ex.Message);
        }
    }

    // ------------------------------------------------------------------ play

    private void PlayClassic_Click(object sender, RoutedEventArgs e) => Play(GameProfile.Classic);

    private void PlaySteelBlades_Click(object sender, RoutedEventArgs e) => Play(GameProfile.SteelBlades);

    private async void Play(GameProfile profile)
    {
        if (_busy || _running is not null) return;
        if (!_ws.HasBase)
        {
            ShowSetup(canGoBack: false);
            return;
        }
        _busy = true;
        PlayClassic.IsEnabled = PlaySteelBlades.IsEnabled = PlayClassicAdv.IsEnabled = PlaySteelBladesAdv.IsEnabled = false;
        SetState(profile, L("Wird vorbereitet …", "Preparing …"), "Warn");
        var progress = new Progress<string>(Status);
        try
        {
            var settings = _local;
            var ws = _ws;
            var game = _game;
            var process = await Task.Run(() =>
            {
                ProfileService.EnsureReady(ws, settings, profile, progress);
                var dir = ws.ProfileGameDir(profile);
                game.WriteIni(dir);
                // The game window may take the foreground from the launcher (DirectInput reads
                // keyboard and pads only while the game is in front).
                AllowSetForegroundWindow(-1);
                return GameRunner.Start(dir, settings.Serial);
            });
            _running = process;
            _runningProfile = profile;
            _busy = false;
            Status(GameName(profile) + L(" läuft.", " is running."));
            await WatchGame(process);
        }
        catch (Exception ex) when (ex is IOException or InvalidOperationException or InvalidDataException or UnauthorizedAccessException
                                       or System.ComponentModel.Win32Exception)
        {
            _busy = false;
            Status(L("Start fehlgeschlagen: ", "Start failed: ") + ex.Message);
            RefreshState();
        }
    }

    private async Task WatchGame(Process process)
    {
        RefreshState();
        var started = DateTime.Now;
        try
        {
            await process.WaitForExitAsync();
        }
        catch (InvalidOperationException)
        {
            // not our child (found at start-up): poll instead
            while (!process.HasExited) await Task.Delay(1000);
        }
        int code = 0;
        try { code = process.ExitCode; } catch (InvalidOperationException) { }
        var runtime = DateTime.Now - started;
        _running = null;
        if (WindowState == WindowState.Minimized) WindowState = WindowState.Maximized;
        Activate();
        Status(code != 0 && runtime < TimeSpan.FromSeconds(20)
            ? L($"Das Spiel wurde unerwartet beendet (Code 0x{code:X8}). Einzelheiten unter „Protokoll“.",
                $"The game ended unexpectedly (code 0x{code:X8}). Details under \"Log\".")
            : L("Spiel beendet.", "Game ended."));
        RefreshState();
    }

    private Process? FindRunningGame()
    {
        foreach (var p in Process.GetProcessesByName("nhl2004"))
        {
            try
            {
                foreach (var profile in new[] { GameProfile.Classic, GameProfile.SteelBlades })
                {
                    var exe = Path.Combine(_ws.ProfileGameDir(profile), ProfileBuilder.GameExe);
                    if (!string.Equals(p.MainModule?.FileName, exe, StringComparison.OrdinalIgnoreCase)) continue;
                    _runningProfile = profile;
                    return p;
                }
            }
            catch (Exception e) when (e is System.ComponentModel.Win32Exception or InvalidOperationException) { }
            p.Dispose();
        }
        return null;
    }

    // ------------------------------------------------------------------ data

    private void OpenSaves_Click(object sender, RoutedEventArgs e)
    {
        var dir = _ws.SavesDir(GameProfile.Classic);
        Directory.CreateDirectory(dir);
        Shell(dir);
    }

    private void OpenLog_Click(object sender, RoutedEventArgs e)
    {
        var dir = _ws.ProfileGameDir(GameProfile.Classic);
        var log = Path.Combine(dir, "steelblades-d3d8.log");
        var player = Path.Combine(dir, "steelblades-d3d8-player.log");
        // After a test run the player's last session is kept in steelblades-d3d8-player.log.
        if (File.Exists(player) && (!File.Exists(log) || FirstLine(log).Contains("test run"))) log = player;
        if (File.Exists(log)) Shell(log);
        else Status(L("Noch kein Protokoll vorhanden: Es entsteht beim ersten Spielstart.", "No log yet: it is written at the first start."));
    }

    private static string FirstLine(string path)
    {
        try
        {
            // The game may still be writing the log: share it for writing too.
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var reader = new StreamReader(stream);
            return reader.ReadLine() ?? "";
        }
        catch (IOException)
        {
            return "";
        }
    }

    private void Shell(string path)
    {
        try
        {
            Process.Start(new ProcessStartInfo(path) { UseShellExecute = true })?.Dispose();
        }
        catch (System.ComponentModel.Win32Exception ex)
        {
            Status(ex.Message);
        }
    }

    // ------------------------------------------------------------------ setup

    private void ShowSetup_Click(object sender, RoutedEventArgs e) => ShowSetup(canGoBack: true);

    private void ShowSetup(bool canGoBack)
    {
        MainArea.Visibility = Visibility.Collapsed;
        SetupArea.Visibility = Visibility.Visible;
        SetupBack.Visibility = canGoBack ? Visibility.Visible : Visibility.Collapsed;
        InstallButton.Content = _ws.HasBase ? L("ÜBERNEHMEN", "APPLY") : L("SPIEL BAUEN", "BUILD THE GAME");
        ScanSources();
        WatchDiscs(true);
    }

    private void SetupBack_Click(object sender, RoutedEventArgs e)
    {
        WatchDiscs(false);
        SetupArea.Visibility = Visibility.Collapsed;
        MainArea.Visibility = Visibility.Visible;
        RefreshState();
    }

    private void OpenDiscs_Click(object sender, RoutedEventArgs e)
    {
        Directory.CreateDirectory(_local.SourceFolder);
        Shell(_local.SourceFolder);
    }

    private void Rescan_Click(object sender, RoutedEventArgs e) => ScanSources();

    /// <summary>While the setup is open, files dropped into DISCS are checked as they arrive.</summary>
    private void WatchDiscs(bool on)
    {
        _discsWatcher?.Dispose();
        _discsWatcher = null;
        if (!on || !Directory.Exists(_local.SourceFolder)) return;
        var timer = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromSeconds(1.5) };
        timer.Tick += (_, _) =>
        {
            timer.Stop();
            if (SetupArea.Visibility == Visibility.Visible && !_busy) ScanSources();
        };
        _discsWatcher = new FileSystemWatcher(_local.SourceFolder) { EnableRaisingEvents = true };
        FileSystemEventHandler changed = (_, _) => Dispatcher.BeginInvoke(() =>
        {
            timer.Stop();
            timer.Start();
        });
        _discsWatcher.Created += changed;
        _discsWatcher.Deleted += changed;
        _discsWatcher.Changed += changed;
        _discsWatcher.Renamed += (s, a) => changed(s, a);
    }

    private sealed record SourceLine(string Mark, Brush Brush, string Text, string Detail);

    private SourceInventory? ScanSources()
    {
        var lines = new List<SourceLine>();
        var good = (Brush)FindResource("Good");
        var bad = (Brush)FindResource("Blood");
        DiscsPath.Text = _local.SourceFolder;
        SourceInventory? inv = null;
        string? error = null;
        try
        {
            if (Directory.Exists(_local.SourceFolder)) inv = SourceInventory.Scan(_local.SourceFolder);
            else error = L("Ordner nicht gefunden.", "Folder not found.");
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            error = ex.Message;
        }
        void Need(bool ok, string text, string detail) => lines.Add(new(ok ? "✓" : "✗", ok ? good : bad, text, detail));
        string Found(SourceKind kind) => inv?.Get(kind) is { } f ? Path.GetFileName(f.Path) : L("fehlt", "missing");
        Need(inv?.Get(SourceKind.Disc1Iso) is not null, L("NHL 2004 Disc 1 (ISO-Abbild)", "NHL 2004 disc 1 (ISO image)"), Found(SourceKind.Disc1Iso));
        Need(inv?.Get(SourceKind.Disc2Iso) is not null, L("NHL 2004 Disc 2 (ISO-Abbild)", "NHL 2004 disc 2 (ISO image)"), Found(SourceKind.Disc2Iso));
        var exe = inv?.Get(SourceKind.NoCdZip) ?? inv?.Get(SourceKind.CrackInstaller);
        Need(exe is not null, L("NHL 2004 Version 1.04 ohne Kopierschutz", "NHL 2004 version 1.04 without copy protection"),
            exe is not null ? Path.GetFileName(exe.Path)
                : L("NHL-2004_NoCD_Win_EN_For-version-104.zip oder NHL-2004_Patch_Win_EN_Patch-104.exe",
                    "NHL-2004_NoCD_Win_EN_For-version-104.zip or NHL-2004_Patch_Win_EN_Patch-104.exe"));
        if (error is not null) lines.Add(new("!", bad, error, ""));
        SourceList.ItemsSource = lines;
        InstallButton.IsEnabled = !_busy && inv is { CanInstall: true, HasModernExe: true };
        return inv;
    }

    private async void Install_Click(object sender, RoutedEventArgs e)
    {
        var inv = ScanSources();
        if (inv is null || !inv.CanInstall || !inv.HasModernExe) return;
        var serial = GameRegistry.NormalizeSerial(SerialBox.Text);
        if (serial.Length != 20)
        {
            SetupLog.Text = L("Bitte die Seriennummer eingeben (20 Zeichen, z. B. ABCD-EFGH-…).", "Please enter the serial number (20 characters, e.g. ABCD-EFGH-…).");
            return;
        }
        _busy = true;
        InstallButton.IsEnabled = false;
        SetupBack.IsEnabled = false;
        SetupLog.Text = "";
        var progress = new Progress<string>(line =>
        {
            SetupLog.AppendText(line + Environment.NewLine);
            SetupLog.ScrollToEnd();
        });
        try
        {
            _local.Serial = SerialBox.Text.Trim();
            _local.Save(_root);
            _local = LocalSettings.Load(_root);
            _ws = new Workspace(_local.Workspace);
            await Task.Run(() => Build(_ws, _local, inv, progress));
            _busy = false;
            SetupBack.IsEnabled = true;
            SetupBack_Click(this, new RoutedEventArgs());
            Status(L("Fertig gebaut. Viel Spaß!", "Built. Have fun!"));
        }
        catch (Exception ex) when (ex is IOException or InvalidOperationException or InvalidDataException or UnauthorizedAccessException
                                       or System.ComponentModel.Win32Exception)
        {
            _busy = false;
            SetupBack.IsEnabled = true;
            InstallButton.IsEnabled = true;
            SetupLog.AppendText(L("Fehler: ", "Error: ") + ex.Message + Environment.NewLine);
        }
    }

    /// <summary>Builds the game from the files in DISCS: the base installation, then both profiles.</summary>
    internal static void Build(Workspace ws, LocalSettings settings, SourceInventory inv, IProgress<string> log)
    {
        if (!ws.HasBase)
        {
            log.Report(L("Das Spiel wird aus den Disc-Abbildern gebaut …", "Building the game from the disc images …"));
            BaseInstaller.Install(inv.Get(SourceKind.Disc1Iso)!.Path, inv.Get(SourceKind.Disc2Iso)!.Path, ws, log);
        }
        else BaseInstaller.CompletePostInstall(ws, log);
        log.Report(L("NHL 04 Classic wird eingerichtet …", "Setting up NHL 04 Classic …"));
        ProfileService.EnsureReady(ws, settings, GameProfile.Classic, log);
        log.Report(L("Steel Blades of NHL 04 wird eingerichtet …", "Setting up Steel Blades of NHL 04 …"));
        ProfileService.EnsureReady(ws, settings, GameProfile.SteelBlades, log);
        log.Report(L("Fertig.", "Done."));
    }
}

/// <summary>Resolutions of the primary monitor.</summary>
internal static partial class DisplayModes
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DEVMODE
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
        public ushort dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
        public uint dmFields;
        public int dmPositionX, dmPositionY;
        public uint dmDisplayOrientation, dmDisplayFixedOutput;
        public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
        public ushort dmLogPixels;
        public uint dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
        public uint dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern bool EnumDisplaySettingsW(string? device, int mode, ref DEVMODE dm);

    private const int CurrentSettings = -1;

    public static (int W, int H) Current()
    {
        var dm = new DEVMODE { dmSize = (ushort)Marshal.SizeOf<DEVMODE>() };
        return EnumDisplaySettingsW(null, CurrentSettings, ref dm) ? ((int)dm.dmPelsWidth, (int)dm.dmPelsHeight) : (1920, 1080);
    }

    public static List<(int W, int H)> List()
    {
        var set = new HashSet<(int, int)>();
        var dm = new DEVMODE { dmSize = (ushort)Marshal.SizeOf<DEVMODE>() };
        for (int i = 0; EnumDisplaySettingsW(null, i, ref dm); i++)
            if (dm.dmBitsPerPel >= 32 && dm.dmPelsHeight >= 720 && dm.dmPelsWidth >= 1024)
                set.Add(((int)dm.dmPelsWidth, (int)dm.dmPelsHeight));
        return set.OrderByDescending(r => r.Item1 * r.Item2).ThenByDescending(r => r.Item1).ToList();
    }
}
