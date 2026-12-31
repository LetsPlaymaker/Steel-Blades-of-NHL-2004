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
    /// <summary>The profile started (or found running) in this launcher session: its log is the one to open.</summary>
    private GameProfile? _lastPlayed;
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
        AaBox.SelectedIndex = Math.Max(0, Array.IndexOf(GameSettings.AntialiasingChoices, _game.Antialiasing));
        AfBox.SelectedIndex = Math.Max(0, Array.IndexOf(GameSettings.AnisotropyChoices, _game.Anisotropy));
        SharpenBox.SelectedIndex = Math.Max(0, Array.IndexOf(GameSettings.SharpenChoices, _game.Sharpen));
        BloomBox.IsChecked = _game.Bloom;
        GradeBox.SelectedIndex = Math.Clamp(_game.ColorStyle, 0, 2);
        HdIceBox.IsChecked = _game.HdIce;
        EquipmentBox.IsChecked = _game.HdEquipment;
        SsBox.SelectedIndex = Math.Max(0, Array.IndexOf(GameSettings.SupersampleChoices, _game.Supersample));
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
            else if (ImportOutdated())
            {
                // New discs in DISCS, or an update brought new content (music in 1.1): the player would
                // otherwise never learn that APPLY is needed. Show the setup with the reason.
                ShowSetup(canGoBack: true);
                SetupLog.Text = L("Neue Inhalte aus NHL 2005 / 06 / 07 sind bereit (neue Discs in DISCS oder ein Update von Steel Blades). "
                                  + "Bitte ÜBERNEHMEN drücken – das dauert einige Minuten, deine Spielstände bleiben erhalten.",
                                  "New content from NHL 2005 / 06 / 07 is ready (new discs in DISCS or a Steel Blades update). "
                                  + "Please press APPLY – it takes a few minutes, your saved games are kept.");
            }
            _running = FindRunningGame();
            if (_running is not null) _ = WatchGame(_running);
        }
    }

    [DllImport("user32.dll")]
    private static extern bool AllowSetForegroundWindow(int processId);

    private bool ImportOutdated()
    {
        try
        {
            return Directory.Exists(_local.SourceFolder)
                && !SteelBlades.Core.Legacy.LegacyImport.IsCurrent(_ws, SourceInventory.Scan(_local.SourceFolder));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { return false; }
    }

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
        FillRosters();
        UpdateSummary();
    }

    // Roster seasons: NHL 2004's own, and those converted from NHL 2005 / 06 / 07 (if in DISCS).
    private List<string> _rosters = [];

    /// <summary>"März 2004" / "March 2004" for the NHL 2004 roster update the season comes from.</summary>
    private string UpdateMonth(bool german)
    {
        var m = SteelBlades.Core.Legacy.LegacyImport.RosterUpdateMonth(_ws);
        if (m is null || !DateTime.TryParseExact(m, "yyyy-MM", System.Globalization.CultureInfo.InvariantCulture, System.Globalization.DateTimeStyles.None, out var d))
            return german ? "von EA" : "by EA";
        return d.ToString("MMMM yyyy", System.Globalization.CultureInfo.GetCultureInfo(german ? "de-DE" : "en-US"));
    }

    private void FillRosters()
    {
        bool was = _loading;
        _loading = true;
        // The player's own roster files in DISCS (converted once, cheap when nothing changed).
        var ownProblems = new List<string>();
        try { ownProblems = SteelBlades.Core.Legacy.UserRosters.Refresh(_ws, _local.SourceFolder); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { ownProblems.Add(e.Message); }
        _rosters = SteelBlades.Core.Legacy.LegacyImport.AvailableRosters(_ws);
        RosterBox.Items.Clear();
        foreach (var r in _rosters)
            RosterBox.Items.Add(SteelBlades.Core.Legacy.UserRosters.IsOwn(r)
                ? L($"{SteelBlades.Core.Legacy.UserRosters.Label(_ws, r)} (eigener Kader)", $"{SteelBlades.Core.Legacy.UserRosters.Label(_ws, r)} (own roster)")
                : r == SteelBlades.Core.Legacy.LegacyImport.Rosters.Original
                ? L("2003/04 (NHL 2004, Original)", "2003/04 (NHL 2004, original)")
                : r == SteelBlades.Core.Legacy.LegacyImport.Rosters.Nhl04Update
                    ? L($"2003/04 (NHL 2004, Update {UpdateMonth(true)})", $"2003/04 (NHL 2004, update {UpdateMonth(false)})")
                : r == SteelBlades.Core.Legacy.LegacyImport.Rosters.Nhl05
                    ? L("2004/05 (aus NHL 2005)", "2004/05 (from NHL 2005)")
                    : r == SteelBlades.Core.Legacy.LegacyImport.Rosters.Nhl06
                        ? L("2005/06 (aus NHL 06)", "2005/06 (from NHL 06)")
                        : L("2006/07 (aus NHL 07)", "2006/07 (from NHL 07)"));
        RosterBox.SelectedIndex = Math.Max(0, _rosters.IndexOf(SteelBlades.Core.Legacy.LegacyImport.SelectedRoster(_ws)));
        RosterBox.IsEnabled = _rosters.Count > 1;
        RosterNote.Text = (_rosters.Count > 1
            ? L("Gilt für beide Spiele. Jede Saison hat eigene Spielstände.", "Applies to both games. Each season has its own saved games.")
            : L("Weitere Kader: NHL 2005 Disc 2, NHL 06, NHL 07 oder EAs Kader-Update für NHL 2004 in den DISCS-Ordner legen und das Spiel neu bauen.",
                "More rosters: put NHL 2005 disc 2, NHL 06, NHL 07 or EA's NHL 2004 roster update into the DISCS folder and rebuild the game."))
            + " " + L("Eigene Kader (z. B. aus der Community): einen Ordner mit der db.viv in DISCS legen, er erscheint hier unter seinem Namen.",
                      "Own rosters (e.g. from the community): put a folder with the db.viv into DISCS; it shows up here under its name.")
            + (ownProblems.Count > 0 ? " " + string.Join(" ", ownProblems) : "");
        _loading = was;
        FillSoundtracks();
        FillClocks();
        FillCommentary();
        FillAnnouncer();
    }

    // The announcer (Jim Hughson, NHL 2004 and NHL 06's recordings): how many players of the picked season he names.
    private void FillCommentary()
    {
        var season = SteelBlades.Core.Legacy.LegacyImport.SelectedRoster(_ws);
        var c = SteelBlades.Core.Legacy.CommentaryImport.CoverageOf(_ws, season);
        bool nhl06 = SteelBlades.Core.Legacy.CommentaryImport.Added(_ws) > 0;
        if (c is null || c.Players == 0)
        {
            CommentaryText.Text = L("Jim Hughson (NHL 2004)", "Jim Hughson (NHL 2004)");
            CommentaryNote.Text = "";
            return;
        }
        CommentaryText.Text = c.Missing.Length == 0
            ? L($"Jim Hughson nennt alle {c.Players} aufgestellten NHL-Spieler dieser Saison beim Namen.",
                $"Jim Hughson calls all {c.Players} dressed NHL players of this season by name.")
            : L($"Jim Hughson nennt {c.Named} von {c.Players} aufgestellten NHL-Spielern dieser Saison beim Namen.",
                $"Jim Hughson calls {c.Named} of {c.Players} dressed NHL players of this season by name.");
        var notes = new List<string>();
        if (c.Missing.Length > 0)
        {
            var names = string.Join(", ", c.Missing.Take(6)) + (c.Missing.Length > 6 ? L($" und {c.Missing.Length - 6} weitere", $" and {c.Missing.Length - 6} more") : "");
            notes.Add(nhl06
                ? L($"Ohne Namen: {names}. Sie gibt es nur in NHL 07, gesprochen von einem anderen Kommentator, und Stimmen werden nicht gemischt.",
                    $"Without a name: {names}. Only NHL 07 has them, spoken by another commentator, and voices are not mixed.")
                : L($"Ohne Namen: {names}. Mit NHL 06 im DISCS-Ordner (gleicher Kommentator) kommen viele dazu: das Spiel danach neu bauen.",
                    $"Without a name: {names}. NHL 06 in the DISCS folder (same commentator) adds many of them: rebuild the game afterwards."));
        }
        if (season != SteelBlades.Core.Legacy.LegacyImport.Rosters.Original && nhl06)
            notes.Add(L("Namen aus NHL 2004 und NHL 06, beide von Jim Hughson.", "Names from NHL 2004 and NHL 06, both by Jim Hughson."));
        notes.Add(L("Der Hallensprecher sagt bei jedem Spieler die Rückennummer.", "The arena announcer calls every player's number."));
        CommentaryNote.Text = string.Join(" ", notes);
    }

    // The arena announcer: NHL 2004's (English), the German one of NHL 06/07, or NHL 2004's with the names of
    // NHL 06/07 (the same voice and recordings; RinkSpeechImport).
    private void FillAnnouncer()
    {
        bool german = SteelBlades.Core.Legacy.RinkSpeechImport.Imported(_ws);
        bool english07 = SteelBlades.Core.Legacy.RinkSpeechImport.Imported(_ws, SteelBlades.Core.Legacy.RinkSpeechImport.GroupEn07);
        bool was = _loading;
        _loading = true;
        AnnouncerGerman.IsEnabled = german;
        AnnouncerEnglish07.IsEnabled = english07;
        AnnouncerBox.SelectedIndex = german && _game.GermanAnnouncer ? 1 : english07 && _game.English07Announcer ? 2 : 0;
        _loading = was;
        AnnouncerBox.IsEnabled = german || english07;
        AnnouncerNote.Text = AnnouncerBox.SelectedIndex switch
        {
            1 => L("Deutsch: Ansagen, Rückennummern und die Namen der Spieler, die der deutsche Sprecher kennt (aus NHL 07 über 3000, auch Crosby und Owetschkin). Einige seltene Ansagen bleiben vorerst englisch.",
                   "German: lines, jersey numbers and the names of the players the German announcer knows (over 3000 from NHL 07, Crosby and Ovechkin too). A few rare lines stay English for now."),
            2 => L("Derselbe Sprecher wie in NHL 2004 (gleiche Aufnahmen), dazu die Namen aus NHL 06/07: aus NHL 07 über 2100 Spieler mehr, auch Crosby und Owetschkin.",
                   "The same announcer as in NHL 2004 (the same recordings), plus the names of NHL 06/07: over 2100 more players from NHL 07, Crosby and Ovechkin too."),
            _ when german || english07 => L("Das Original von NHL 2004.", "NHL 2004's original."),
            _ => L("Weitere Sprecher brauchen NHL 06 oder NHL 07 im Ordner DISCS (danach ÜBERNEHMEN).", "More announcers need NHL 06 or NHL 07 in the DISCS folder (then APPLY)."),
        };
    }

    private void Announcer_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (_loading) return;
        _game.GermanAnnouncer = AnnouncerBox.SelectedIndex == 1;
        _game.English07Announcer = AnnouncerBox.SelectedIndex == 2;
        SaveSettings();
        FillAnnouncer();
    }

    // EA Trax soundtrack: NHL 2004's own, the menu songs of NHL 2005 / 06 / 07 (if in DISCS), or all.
    private List<string> _soundtracks = [];

    private void FillSoundtracks()
    {
        bool was = _loading;
        _loading = true;
        var music = SteelBlades.Core.Legacy.MusicImport.Songs(_ws);
        _soundtracks = SteelBlades.Core.Legacy.MusicImport.Available(_ws);
        SoundtrackBox.Items.Clear();
        foreach (var t in _soundtracks)
        {
            int n = music.Count(s => s.Game == t);
            SoundtrackBox.Items.Add(t switch
            {
                SteelBlades.Core.Legacy.MusicImport.Soundtracks.Original => L("NHL 2004 (Original)", "NHL 2004 (original)"),
                SteelBlades.Core.Legacy.MusicImport.Soundtracks.All => L($"Alle ({music.Count + 10} Songs)", $"All ({music.Count + 10} songs)"),
                SteelBlades.Core.Legacy.MusicImport.Soundtracks.Nhl05 => L($"NHL 2005 ({n} Songs)", $"NHL 2005 ({n} songs)"),
                SteelBlades.Core.Legacy.MusicImport.Soundtracks.Nhl06 => L($"NHL 06 ({n} Songs)", $"NHL 06 ({n} songs)"),
                _ => L($"NHL 07 ({n} Songs)", $"NHL 07 ({n} songs)"),
            });
        }
        SoundtrackBox.SelectedIndex = Math.Max(0, _soundtracks.IndexOf(SteelBlades.Core.Legacy.MusicImport.Selected(_ws)));
        SoundtrackBox.IsEnabled = _soundtracks.Count > 1;
        SoundtrackNote.Text = _soundtracks.Count > 1
            ? L("Menümusik beider Spiele, im Spiel unter EA Trax einzeln an- und abwählbar. Bei „Alle“ spielt jeder Start bis zu 20 Songs. Im Match bleibt NHL 2004s Arena-Musik.",
                "Menu music of both games; switch single songs on and off in the game under EA Trax. With “All” each start plays up to 20 songs. Matches keep NHL 2004's arena music.")
            : L("Weitere Soundtracks: NHL 2005 Disc 2, NHL 06 oder NHL 07 in den DISCS-Ordner legen und das Spiel neu bauen.",
                "More soundtracks: put NHL 2005 disc 2, NHL 06 or NHL 07 into the DISCS folder and rebuild the game.");
        _loading = was;
    }

    private List<string> _clocks = [];

    private void FillClocks()
    {
        bool was = _loading;
        _loading = true;
        _clocks = ["nhl04", .. SteelBlades.Core.Legacy.ScoreboardImport.Imported(_ws)];
        ClockBox.Items.Clear();
        foreach (var c in _clocks)
            ClockBox.Items.Add(c switch
            {
                "nhl04" => L("NHL 2004 (Original)", "NHL 2004 (original)"),
                "nhl05" => "NHL 2005",
                "nhl06" => "NHL 06",
                _ => "NHL 07",
            });
        ClockBox.SelectedIndex = Math.Max(0, _clocks.IndexOf(_game.ScoreClock));
        ClockBox.IsEnabled = _clocks.Count > 1;
        ClockNote.Text = _clocks.Count > 1
            ? L("Die Anzeige von Spielstand, Zeit, Drittel, Meldungen und Überzahl im Look des gewählten Spiels, in beiden Profilen. Sie erscheint wie in NHL 2004 bei Unterbrechungen.",
                "Score, time, period, messages and power play in the look of the chosen game, in both profiles. Like NHL 2004's it shows at stoppages.")
            : L("Weitere Anzeigetafeln: NHL 2005 Disc 2, NHL 06 oder NHL 07 in den DISCS-Ordner legen und das Spiel neu bauen.",
                "More score clocks: put NHL 2005 disc 2, NHL 06 or NHL 07 into the DISCS folder and rebuild the game.");
        _loading = was;
    }

    private void Clock_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (_loading || ClockBox.SelectedIndex < 0 || ClockBox.SelectedIndex >= _clocks.Count) return;
        _game.ScoreClock = _clocks[ClockBox.SelectedIndex];
        SaveSettings();
        Status(L("Anzeigetafel gewählt. Sie gilt ab dem nächsten Spielstart.", "Score clock chosen. It applies from the next start."));
    }

    private void Soundtrack_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (_loading || SoundtrackBox.SelectedIndex < 0 || SoundtrackBox.SelectedIndex >= _soundtracks.Count) return;
        try
        {
            SteelBlades.Core.Legacy.MusicImport.Select(_ws, _soundtracks[SoundtrackBox.SelectedIndex]);
            Status(L("Soundtrack gewählt. Er gilt ab dem nächsten Spielstart.", "Soundtrack chosen. It applies from the next start."));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            Status(ex.Message);
        }
    }

    private void Roster_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (_loading || RosterBox.SelectedIndex < 0 || RosterBox.SelectedIndex >= _rosters.Count) return;
        try
        {
            SteelBlades.Core.Legacy.LegacyImport.SelectRoster(_ws, _rosters[RosterBox.SelectedIndex]);
            Status(L("Kader gewählt. Er gilt ab dem nächsten Spielstart.", "Roster chosen. It applies from the next start."));
            FillCommentary();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            Status(ex.Message);
        }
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

    internal void ScrollSettingsToEndForTest()
    {
        SettingsScroll.ScrollToEnd();
        ClassicAdvancedScroll.ScrollToEnd();
    }

    private void UpdateSummary()
    {
        var (w, h) = _game.Width > 0 ? (_game.Width, _game.Height) : _monitor;
        var parts = new List<string> { _game.Fullscreen ? L("Vollbild", "Fullscreen") : L("Fenster", "Window") };
        if (_game.Width > 0 || _game.Fullscreen) parts.Add($"{w} × {h}");
        else parts.Add(L("¾ der Bildschirmhöhe", "¾ of the screen height"));
        parts.Add(_game.Widescreen ? L("Breitbild", "Widescreen") : "4:3");
        parts.Add(_game.FpsLimit > 0 ? $"{_game.FpsLimit} fps" : _game.VSync ? "VSync" : L("ohne Begrenzung", "no limit"));
        if (_game.Antialiasing > 0) parts.Add($"{_game.Antialiasing}x AA");
        if (_game.Supersample > 100 && _game.Fullscreen) parts.Add($"SSAA {_game.Supersample} %");
        bool hdIce = SteelBlades.Core.Legacy.IceImport.Imported(_ws);
        if (_game.HdIce && hdIce) parts.Add(L("HD-Eis", "HD ice"));
        if (_game.ColorStyle > 0) parts.Add(_game.ColorStyle == 1 ? L("TV-Farben", "TV colours") : L("kräftige Farben", "vivid colours"));
        if (_game.SkipIntros) parts.Add(L("ohne Intros", "no intros"));
        bool equipment = SteelBlades.Core.Legacy.EquipmentImport.Imported(_ws);
        if (_game.HdEquipment && equipment) parts.Add(L("Ausrüstung 06/07", "06/07 equipment"));
        HdIceBox.IsEnabled = hdIce;
        EquipmentBox.IsEnabled = equipment;
        HdIceHint.Text = hdIce
            ? L("Mittelkreis der Saisons 2004-05 bis 2006-07, Puck ab 2005-06 sowie EA-, NHL- und NHLPA-Logos in hoher Auflösung (je nach Discs in DISCS).",
                "Centre ice of the 2004-05 to 2006-07 seasons, the puck from 2005-06 and the EA, NHL and NHLPA logos in high resolution (depending on the discs in DISCS).")
            : L("Braucht NHL 2005 Disc 1, NHL 06 oder NHL 07 im Ordner DISCS (danach ÜBERNEHMEN).",
                "Needs NHL 2005 disc 1, NHL 06 or NHL 07 in the DISCS folder (then APPLY).");
        SummaryDisplay.Text = string.Join(" · ", parts);
        SummaryInput.Text = _game.XInputBridge
            ? L("Tastatur, Gamepads (Xbox, PlayStation)", "Keyboard, gamepads (Xbox, PlayStation)")
            : L("Tastatur, Controller über DirectInput", "Keyboard, controllers through DirectInput");
        SummarySaves.Text = SteelBlades.Core.Legacy.LegacyImport.SavesDir(_ws, GameProfile.Classic);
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
        _game.Antialiasing = GameSettings.AntialiasingChoices[Math.Max(0, AaBox.SelectedIndex)];
        _game.Anisotropy = GameSettings.AnisotropyChoices[Math.Max(0, AfBox.SelectedIndex)];
        _game.Sharpen = GameSettings.SharpenChoices[Math.Max(0, SharpenBox.SelectedIndex)];
        _game.Bloom = BloomBox.IsChecked == true;
        _game.ColorStyle = Math.Max(0, GradeBox.SelectedIndex);
        _game.HdIce = HdIceBox.IsChecked == true;
        _game.HdEquipment = EquipmentBox.IsChecked == true;
        _game.Supersample = GameSettings.SupersampleChoices[Math.Max(0, SsBox.SelectedIndex)];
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
        if (page == ClassicAdvanced) ClassicAdvancedScroll.ScrollToTop();
    }

    internal void ShowSteelBladesAdvancedForTest() => ShowAdvanced(SteelBladesAdvanced);

    internal void ShowClassicAdvancedForTest() => ShowAdvanced(ClassicAdvanced);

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
        Button[] buttons = profile == GameProfile.Classic ? [PlayClassic, PlayClassicAdv] : [PlaySteelBlades, PlaySteelBladesAdv];
        var labels = buttons.Select(b => b.Content).ToArray();
        foreach (var b in buttons)
        {
            b.Content = L("STARTET …", "STARTING …");
            b.Foreground = (Brush)FindResource("Ink");
        }
        try
        {
            var settings = _local;
            var ws = _ws;
            var game = _game;
            bool rebuilt = false;
            var start = Task.Run(() =>
            {
                rebuilt = ProfileService.EnsureReady(ws, settings, profile, progress);
                var dir = ws.ProfileGameDir(profile);
                game.WriteIni(dir);
                // The game window may take the foreground from the launcher (DirectInput reads
                // keyboard and pads only while the game is in front).
                AllowSetForegroundWindow(-1);
                return GameRunner.Start(dir, settings.Serial);
            });
            // The button fills evenly from the click to the game's window, over the time that took last time
            // on this PC: the profile check before the start is part of it (player feedback 28.12.2026: the
            // fill waited at the start and was not half full when the game came up).
            var watch = Stopwatch.StartNew();
            double expected = LaunchSeconds.Load(ws.Root), value = 0;
            Process? process = null;
            while (watch.Elapsed < TimeSpan.FromSeconds(60))
            {
                if (process is null && start.IsCompleted) process = await start;   // a failed start throws here
                if (process is not null && GameWindowShown(process)) break;
                value = LaunchFill(watch.Elapsed.TotalSeconds, expected);
                Fill(buttons, value);
                await Task.Delay(30);
            }
            process ??= await start;
            // A rebuild after an import takes much longer than a start and is not one to learn from.
            if (!rebuilt && !process.HasExited && watch.Elapsed < TimeSpan.FromSeconds(60))
                LaunchSeconds.Save(ws.Root, expected, watch.Elapsed.TotalSeconds);
            // the rest in a fifth of a second
            for (var end = Stopwatch.StartNew(); end.ElapsedMilliseconds < 200; await Task.Delay(15))
                Fill(buttons, value + (1 - value) * end.ElapsedMilliseconds / 200.0);
            Fill(buttons, 1);
            await Task.Delay(150);
            RestoreButtons(buttons, labels);
            _running = process;
            _runningProfile = profile;
            _lastPlayed = profile;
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
        finally
        {
            RestoreButtons(buttons, labels);
        }
    }

    private static void RestoreButtons(Button[] buttons, object[] labels)
    {
        for (int i = 0; i < buttons.Length; i++)
        {
            buttons[i].Tag = null;
            buttons[i].Content = labels[i];
            buttons[i].ClearValue(ForegroundProperty);
        }
    }

    /// <summary>
    /// The fill after <paramref name="seconds"/> of a start expected to take <paramref name="expected"/> seconds: even up
    /// to 92 %, then slowly towards 99 % if the game takes longer than last time.
    /// </summary>
    private static double LaunchFill(double seconds, double expected)
    {
        double even = 0.92 * seconds / expected;
        return even <= 0.92 ? even : 0.92 + 0.07 * (1 - Math.Exp(-(seconds - expected) / Math.Max(2, expected / 2)));
    }

    private static void Fill(Button[] buttons, double? value)
    {
        foreach (var b in buttons) b.Tag = value;
    }

    /// <summary>The game has shown its window (or ended).</summary>
    private static bool GameWindowShown(Process process)
    {
        try
        {
            process.Refresh();
            return process.HasExited || process.MainWindowHandle != IntPtr.Zero;
        }
        catch (InvalidOperationException) { return true; }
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
        // A crash is reported by the renderer's crash handler ("crash: ..." lines in the log), at any time;
        // an error code in the first seconds also means the game did not come up.
        bool crashed = LogHasCrash(_runningProfile) || (code != 0 && runtime < TimeSpan.FromSeconds(20));
        Status(crashed
            ? L($"Das Spiel wurde unerwartet beendet (Code 0x{code:X8}). Einzelheiten unter „Protokoll“ – bitte bei einer Fehlermeldung mitschicken.",
                $"The game ended unexpectedly (code 0x{code:X8}). Details under \"Log\" – please attach it to a bug report.")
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
                    _lastPlayed = profile;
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
        var dir = SteelBlades.Core.Legacy.LegacyImport.SavesDir(_ws, GameProfile.Classic);
        Directory.CreateDirectory(dir);
        Shell(dir);
    }

    private void OpenLog_Click(object sender, RoutedEventArgs e)
    {
        // The log of the game played last: of the running/last started profile, else the newer of the two.
        var log = _lastPlayed is { } p ? PlayerLog(p)
            : new[] { GameProfile.SteelBlades, GameProfile.Classic }.Select(PlayerLog).OfType<string>()
                .OrderByDescending(File.GetLastWriteTimeUtc).FirstOrDefault();
        if (log is not null && File.Exists(log)) Shell(log);
        else Status(L("Noch kein Protokoll vorhanden: Es entsteht beim ersten Spielstart.", "No log yet: it is written at the first start."));
    }

    /// <summary>The profile's log of the player's last session, or null if there is none yet.</summary>
    private string? PlayerLog(GameProfile profile)
    {
        var dir = _ws.ProfileGameDir(profile);
        var log = Path.Combine(dir, "steelblades-d3d8.log");
        var player = Path.Combine(dir, "steelblades-d3d8-player.log");
        // After a test run the player's last session is kept in steelblades-d3d8-player.log.
        if (File.Exists(player) && (!File.Exists(log) || FirstLine(log).Contains("test run"))) log = player;
        return File.Exists(log) ? log : null;
    }

    private bool LogHasCrash(GameProfile profile)
    {
        if (PlayerLog(profile) is not { } log) return false;
        try
        {
            using var stream = new FileStream(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var reader = new StreamReader(stream);
            while (reader.ReadLine() is { } line)
                if (line.StartsWith("crash:", StringComparison.Ordinal)) return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        return false;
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
        var exe = inv?.ModernExe;
        var unusable = inv?.Get(SourceKind.UnusableExe);
        bool unusableSafeDisc = unusable is not null && KnownFiles.IdentifyExeById(unusable.Detail) is { SafeDiscProtected: true };
        Need(exe is not null, L("NHL 2004 Version 1.04 ohne Kopierschutz", "NHL 2004 version 1.04 without copy protection"),
            exe is not null ? Path.GetFileName(exe.Path)
                : unusable is not null && unusableSafeDisc
                    ? L($"„{Path.GetFileName(unusable.Path)}“ abgelehnt: das ist die nhl2004.exe 1.0 von der Disc (SafeDisc)",
                        $"\"{Path.GetFileName(unusable.Path)}\" rejected: this is the nhl2004.exe 1.0 from the disc (SafeDisc)")
                : unusable is not null
                    ? L($"„{Path.GetFileName(unusable.Path)}“ abgelehnt: diese nhl2004.exe fragt beim Start nach der CD",
                        $"\"{Path.GetFileName(unusable.Path)}\" rejected: this nhl2004.exe asks for the CD at start-up")
                    : L("nhl2004.exe, Version 1.04 (siehe README)", "nhl2004.exe, version 1.04 (see README)"));
        // Optional: NHL 2005, NHL 06 and NHL 07 (same engine) add player photos, jerseys and their rosters.
        var optional = (Brush)FindResource("Muted");
        void Optional(SourceKind kind, string text, string de, string en) => lines.Add(
            (kind == SourceKind.Nhl04RosterUpdate && inv is not null ? SteelBlades.Core.Legacy.LegacyImport.LatestRosterUpdate04(inv) : inv?.Get(kind)) is { } f
            ? new("✓", good, text, Path.GetFileName(f.Path))
            : new("○", optional, text, L("optional – " + de, "optional – " + en)));
        Optional(SourceKind.Nhl06Disc, L("NHL 06 (ISO-Abbild)", "NHL 06 (ISO image)"),
            "Spielerfotos, über 100 Trikots, Kader 2005/06, Torwartmasken, 3D-Gesichter, Musik", "player photos, over 100 jerseys, 2005/06 rosters, goalie masks, 3D faces, music");
        Optional(SourceKind.Nhl05Disc2, L("NHL 2005 Disc 2 (ISO oder BIN/CUE)", "NHL 2005 disc 2 (ISO or BIN/CUE)"),
            "Spielerfotos, Kader 2004/05, Musik", "player photos, 2004/05 rosters, music");
        Optional(SourceKind.Nhl05Disc1, L("NHL 2005 Disc 1 (ISO oder BIN/CUE)", "NHL 2005 disc 1 (ISO or BIN/CUE)"),
            "rund 30 Trikots, Torwartmasken, 3D-Gesichter und HD-Mittelkreise der Saison 2004/05 (mit Disc 2)",
            "about 30 jerseys, goalie masks, 3D faces and HD centre ice of 2004/05 (with disc 2)");
        Optional(SourceKind.Nhl07Disc, L("NHL 07 (ISO-Abbild)", "NHL 07 (ISO image)"),
            "Spielerfotos, rund 40 Trikots (Anaheim, europäische Klubs), Kader 2006/07 mit neuem Ducks-Logo, Torwartmasken, 3D-Gesichter, Musik", "player photos, about 40 jerseys (Anaheim, European clubs), 2006/07 rosters with the new Ducks logo, goalie masks, 3D faces, music");
        Optional(SourceKind.Nhl04RosterUpdate, L("NHL 2004 Kader-Update von EA (.zip/.ros)", "NHL 2004 roster update by EA (.zip/.ros)"),
            "eigene Saison „2003/04 Update“: Trades bis März 2004, über 100 Rookies", "season \"2003/04 update\": trades up to March 2004, over 100 rookies");
        Optional(SourceKind.Nhl05RosterUpdate, L("NHL 2005 Kader-Update von EA (db.viv)", "NHL 2005 roster update by EA (db.viv)"),
            "Kader 2004/05 auf Stand Oktober 2004 (83 Wechsel)", "2004/05 rosters as of October 2004 (83 moves)");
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
            FillRosters();
            UpdateSummary();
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
        SteelBlades.Core.Legacy.LegacyImport.EnsureCurrent(ws, inv, log);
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
