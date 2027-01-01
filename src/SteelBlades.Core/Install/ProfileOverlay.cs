using System.Text;

namespace SteelBlades.Core.Install;

/// <summary>
/// A file a profile adds or replaces on top of the base installation: given as bytes, or as a file
/// on disk with its known SHA-256 (large files from the NHL 05/06 import are only read when copied).
/// </summary>
public sealed class OverlayFile
{
    private byte[]? _bytes;
    private string? _sha256;

    public OverlayFile(string path, byte[] bytes, string origin)
    {
        Path = path;
        _bytes = bytes;
        Origin = origin;
    }

    private OverlayFile(string path, string sourceFile, string sha256, string origin)
    {
        Path = path;
        SourceFile = sourceFile;
        _sha256 = sha256;
        Origin = origin;
    }

    public static OverlayFile FromFile(string path, string sourceFile, string sha256, string origin) => new(path, sourceFile, sha256, origin);

    public string Path { get; }
    public string Origin { get; }
    /// <summary>The file the content comes from, when not given as bytes.</summary>
    public string? SourceFile { get; }
    public byte[] Bytes => _bytes ??= File.ReadAllBytes(SourceFile!);
    public long Length => _bytes?.Length ?? new FileInfo(SourceFile!).Length;
    public string Sha256 => _sha256 ??= Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(Bytes));
}

/// <summary>
/// The Steel Blades files every profile gets on top of the original game files.
/// All of them are written by this project; none comes from EA or from fan projects, except the
/// optional pictures converted from the player's own NHL 05/06 discs (<see cref="Legacy.LegacyImport"/>).
/// </summary>
public static class ProfileOverlay
{
    public const string RendererDll = "d3d8.dll";
    public const string ComManifest = "nhl2004.exe.manifest";

    /// <summary>Folder of the announcer samples in the Steel Blades game folder (camera.cpp plays them).</summary>
    public const string VoiceFolder = "steelblades";

    public static IReadOnlyList<OverlayFile> Build(Workspace ws, GameProfile profile, string? sourceFolder = null)
    {
        var fixes = profile == GameProfile.SteelBlades ? FrontEndFixes.Concat(SteelBladesFixes) : FrontEndFixes;
        // A development checkout builds the renderer into the workspace; a release brings it in files\.
        var renderer = Path.Combine(ws.NativeBuildDir, "d3d8", RendererDll);
        if (!File.Exists(renderer)) renderer = AppFiles.Renderer;
        if (!File.Exists(renderer))
            throw new InvalidOperationException($"Renderer missing: '{renderer}' (run src\\native\\d3d8\\build.cmd).");
        return
        [
            new OverlayFile(RendererDll, File.ReadAllBytes(renderer), "steelblades:d3d8 (Direct3D 8 on 9Ex)"),
            new OverlayFile(ComManifest, Encoding.UTF8.GetBytes(FrontEndComManifest), "steelblades:com-manifest"),
            .. fixes
                .Concat(LogoPlaceholderPages.Select(page => new FrontEndFix(page, [new("images2/logos/nhl/", "images2/logos/", All: true)])))
                .Concat(ArrowButtonPages.Select(page => new FrontEndFix(page, ArrowButtonEdits)))
                .GroupBy(f => f.Path, StringComparer.OrdinalIgnoreCase)
                .Select(g => Patch(ws, g.Key, [.. g.SelectMany(f => f.Edits)])),
            .. profile == GameProfile.SteelBlades ? Voices(sourceFolder) : [],
            .. Legacy.LegacyImport.Overlay(ws, profile),
        ];
    }

    /// <summary>Number of announcer samples (files\voice\voice1..4.wav; camera.cpp plays voice1).</summary>
    public const int VoiceCount = 4;

    /// <summary>The announcer samples the launcher brings in files\voice (assets/voice in the repository).</summary>
    private static IEnumerable<OverlayFile> Voices(string? sourceFolder)
    {
        _ = sourceFolder;
        for (int id = 1; id <= VoiceCount; id++)
            if (File.Exists(AppFiles.Voice(id)))
                yield return new OverlayFile(Path.Combine(VoiceFolder, $"voice{id}.wav"), File.ReadAllBytes(AppFiles.Voice(id)), $"steelblades:voice{id}");
    }

    private sealed record Edit(string Old, string New, bool All = false, bool Regex = false);

    /// <summary>
    /// Steel Blades only. The side view and its turn at each period start (d3d8.dll, camera.cpp)
    /// build on the Broadcast camera (camera type 4, hidden in EA's options): every screen sets it
    /// once it has loaded, after the screen's own setup (which may load saved settings). A camera
    /// chosen in the game options is ignored.
    /// </summary>
    private static readonly FrontEndFix[] SteelBladesFixes =
    [
        new(@"fe\COMMON\js\GUI_FrameWork.js",
        [new("\tSystem.GUI.playSFX(0);\r\n\tSystem.GUI.isNavigatingProp",
             "\tSystem.GUI.playSFX(0);\r\n" +
             "\t// Steel Blades: the side view needs the Broadcast camera.\r\n" +
             "\tsetTimeout(function () { try { window.external.GameInterface.LeagueServerInterface.LeagueDispatch.ProviderInterface.GameDataInterface.CameraType = 4; } catch (e) { } }, 300);\r\n" +
             "\tSystem.GUI.isNavigatingProp")]),
        // The rules chosen in the launcher: top.SbRules (set by d3d8.dll at the main menu) onto
        // the game's settings once the game setup is entered. Not earlier: the setters crash
        // while the setup data is not loaded. Keys starting with Sb are for d3d8.dll only
        // (FightDifficulty can not be set through this object at all).
        new(@"fe\nhl\js\game_setup_interface.js",
        [new("\tinitControllers();",
             "\tinitControllers();\r\n" +
             "\t// Steel Blades: the rules chosen in the launcher.\r\n" +
             "\ttry { var sbRules = top.SbRules; if (sbRules && oGameData.canChangeRules()) for (var k in sbRules) if (k.indexOf('Sb') != 0) oGameData[k] = sbRules[k]; } catch (e) { }")]),
        new(@"fe\nhl\js\game_options_interface.js",
        [new("function changeCameraType()\r\n{\r\n    oGameData.CameraType = drpCameraType.Selected;\r\n}",
             "function changeCameraType()\r\n{\r\n    // Steel Blades: always the Broadcast camera (side view).\r\n    oGameData.CameraType = 4;\r\n}")]),
    ];

    private sealed record FrontEndFix(string Path, Edit[] Edits);

    /// <summary>Skips the start sequence on any key, click or pad button (see FrontEndFixes).</summary>
    private const string SkipIntroScript =
        "<TEXTAREA id=\"sbSkipKeys\" style=\"position:absolute;top:0px;left:0px;height:0px;width:0px;\"></TEXTAREA>\r\n" +
        "<script>\r\n" +
        "var bSbSkipped = false;\r\n" +
        "function SbSkipIntro()\r\n{\r\n" +
        "\tif (bSbSkipped) return;\r\n\tbSbSkipped = true;\r\n" +
        "\ttry { NHLMovie.Stop(); } catch (e) {}\r\n" +
        "\tparent.location.href = \"quick_intro.html\";\r\n}\r\n" +
        "document.attachEvent(\"onkeydown\", SbSkipIntro);\r\n" +
        "document.attachEvent(\"onmousedown\", SbSkipIntro);\r\n" +
        "setTimeout(\"try { sbSkipKeys.focus(); } catch (e) {}\", 200);\r\n" +
        "</script>\r\n";


    /// <summary>
    /// Pages whose logo images start with a placeholder from a "logos/nhl/" folder that never
    /// existed (the logos lie directly in images2/logos/, where the scripts look). Until the
    /// script sets the team's logo, these pages showed a broken-image icon.
    /// </summary>
    private static readonly string[] LogoPlaceholderPages =
    [
        @"fe\nhl\html\coaching_strategies.html", @"fe\nhl\html\dynasty_central.html",
        @"fe\nhl\html\dynasty_team_select.html", @"fe\nhl\html\dynasty_team_select2.html",
        @"fe\nhl\html\franchise_central.html", @"fe\nhl\html\loadingKeyPlayers.html",
        @"fe\nhl\html\loadingPlayerStatus.html", @"fe\nhl\html\rookie_draft.html",
        @"fe\nhl\html\team_reports.html",
    ];

    /// <summary>
    /// Pages with small left/right buttons beside a team or view list. Their pictures were NHL 2003's
    /// images/dropdown/togg*_nml.gif, never shipped with NHL 2004: two broken-image boxes, e.g. next
    /// to the team logo in the season calendar. NHL 2004's own 16x16 arrows take their place. These
    /// have no _hov/_dwn variants, so the hover swap (name with "nml" replaced) keeps the same picture.
    /// </summary>
    private static readonly string[] ArrowButtonPages =
    [
        @"fe\nhl\html\awards.html", @"fe\nhl\html\coaching_strategies.html", @"fe\nhl\html\custom_teams.html",
        @"fe\nhl\html\draft_round.html", @"fe\nhl\html\fantasy_draft_round.html", @"fe\nhl\html\league_calendar.html",
        @"fe\nhl\html\player_stats.html", @"fe\nhl\html\team_standings.html", @"fe\nhl\html\team_stats.html",
        @"fe\nhl\html\team_streaks.html", @"fe\nhl\html\team_trades.html", @"fe\nhl\html\view_rosters.html",
    ];

    private static readonly Edit[] ArrowButtonEdits =
    [
        new("../images/dropdown/toggleft_nml.gif", "../images2/widgets/left_arrow00.gif", All: true),
        new("../images/dropdown/toggright_nml.gif", "../images2/widgets/right_arrow00.gif", All: true),
    ];

    /// <summary>
    /// The shared button handlers set the button picture from aImgs[id + "_hov"/"_nml"/"_dwn"]. Some
    /// pages never call initButton for their arrow buttons (the call is commented out); hovering them
    /// then set the picture to "undefined", a broken image. The handlers now keep the picture when
    /// no variant is known.
    /// </summary>
    private static Edit[] GuardedImageSwaps() =>
    [
        .. new[] { "hov", "nml", "dwn" }.Select(state => new Edit(
            $"oEl.children(0).src = aImgs[ oEl.id + \"_{state}\" ];",
            $"if (aImgs[ oEl.id + \"_{state}\" ]) oEl.children(0).src = aImgs[ oEl.id + \"_{state}\" ];", All: true)),
    ];

    /// <summary>
    /// frame_b, frame_b1 and frame_b2 are empty layers (their image is always '') from y 247 to 757,
    /// above the EA Trax buttons at y 562 (z-index 4 over 3). The old IE let clicks through empty
    /// layers; today's engine does not, so the music player did not react to the mouse. They now end
    /// at y 560.
    /// </summary>
    private static Edit FrameBHeight(string id) => new(
        $"#{id}\r\n{{\r\n\tz-index: \t\t\t4;\r\n\tposition: \t\t\tabsolute;\r\n\ttop: \t\t\t\t247px;\r\n\tleft: \t\t\t\t0px;\r\n\twidth: \t\t\t207px;\r\n\theight:\t\t\t510px;",
        $"#{id}\r\n{{\r\n\tz-index: \t\t\t4;\r\n\tposition: \t\t\tabsolute;\r\n\ttop: \t\t\t\t247px;\r\n\tleft: \t\t\t\t0px;\r\n\twidth: \t\t\t207px;\r\n\theight:\t\t\t313px;");

    /// <summary>
    /// Small text fixes in EA's HTML front end, applied to copies of the original files.
    /// Each original text must occur exactly once, so a changed base is noticed, not patched blindly.
    /// </summary>
    private static readonly FrontEndFix[] FrontEndFixes =
    [
        // Controller settings: for a pad of the gamepad bridge (d3d8.dll, gamepad.cpp; the game
        // lists it as "Gamepad N") the assigned buttons are shown by their names ("RB", "LT", ...)
        // instead of the bridge's button numbers. The order matches kButtonNames in gamepad.cpp.
        new(@"fe\nhl\js\controller_config_interface.js",
        [new("\ttxtKey12.innerText = controlConfig.Action11;\r\n}",
             "\ttxtKey12.innerText = controlConfig.Action11;\r\n" +
             "\tvar padName = currentControl > 0 ? inputDevice['joystick' + currentControl + 'Name'] : '';\r\n" +
             "\tif (padName && padName.indexOf('Gamepad ') == 0)\r\n" +
             "\t{\r\n" +
             "\t\tvar aPadButtons = ['', 'A', 'X', 'LT', 'Y', 'B', 'Back', 'LB', 'RT', 'Start', 'LS', 'RS', 'RB'];\r\n" +
             "\t\tfor (var k = 1; k <= 12; k++)\r\n" +
             "\t\t{\r\n" +
             "\t\t\tvar oKey = document.all['txtKey' + (k < 10 ? '0' : '') + k];\r\n" +
             "\t\t\tvar n = oKey ? parseInt(oKey.value, 10) : NaN;\r\n" +
             "\t\t\tif (n >= 1 && n <= 12) oKey.value = aPadButtons[n];\r\n" +
             "\t\t}\r\n" +
             "\t}\r\n" +
             "}")]),
        // Start sequence (intro movie, license, title, cameo clip): any key, click or pad button
        // (the gamepad bridge sends Esc/Enter/clicks in menus) skips to quick_intro.html. That page
        // is EA's unused short start: it waits until the main menu is loaded, like the cameo clip
        // does, then ends the title sequence. The launcher option "Skip intros" starts
        // there right away (registry value TitleUrl, see GameRegistry).
        new(@"fe\nhl\html\intro.html", [new("\t\t</span>\r\n\t</BODY>", "\t\t</span>\r\n" + SkipIntroScript + "\t</BODY>")]),
        new(@"fe\nhl\html\license.html", [new("</span>\r\n</BODY>", "</span>\r\n" + SkipIntroScript + "</BODY>")]),
        new(@"fe\nhl\html\title.html", [new("</span>\r\n</BODY>", "</span>\r\n" + SkipIntroScript + "</BODY>")]),
        new(@"fe\nhl\html\sting.html", [new("\t\t</span>\r\n\t</BODY>", "\t\t</span>\r\n" + SkipIntroScript + "\t</BODY>")]),
        new(@"fe\nhl\html\quick_intro.html",
        [new("function DropScreen()\r\n{\r\n\twindow.external.GameInterface.TitleComplete();\r\n}",
             "function DropScreen()\r\n{\r\n" +
             "\tif (!window.external.GameInterface.IsMainLoaded())\r\n" +
             "\t{\r\n\t\tsetTimeout(\"DropScreen()\", 100);\r\n\t\treturn;\r\n\t}\r\n" +
             "\twindow.external.GameInterface.TitleComplete();\r\n}"),
         // The title picture was the page's tiled background. Until the menu zoom reaches the new page
         // (a moment) the view is 1920x1440 or larger at 100 %, and it showed six times side by side
         // (player report 28.12.2026). As one picture over the whole page it looks the same at any zoom.
         new("<body onload=\"Loadpage()\" background='../images2/backgrounds/title.jpg' marginwidth=\"0\" marginheight=\"0\">",
             "<body onload=\"Loadpage()\" bgcolor=\"black\" scroll=\"no\" marginwidth=\"0\" marginheight=\"0\">\r\n" +
             "<img src='../images2/backgrounds/title.jpg' style=\"position:absolute;left:0px;top:0px;width:100%;height:100%;\">")]),
        // These pages build the player-profile box (player_profile.js), which needs ComboBox.js, but
        // never load it. The page script stopped with "ComboBox is undefined", the menu never
        // finished navigating and ignored every later click: the player was stuck on the screen.
        new(@"fe\nhl\html\manage_created_players.html",
        [new("\t<script language='javascript' src='../../NHL/js/player_profile.js'></script>",
             "\t<script language='javascript' src='../../nhl/js/ComboBox.js'></script>\r\n" +
             "\t<script language='javascript' src='../../NHL/js/player_profile.js'></script>")]),
        new(@"fe\nhl\html\import_created_players.html",
        [new("\t<script language='javascript' src='../../NHL/js/player_profile.js'></script>",
             "\t<script language='javascript' src='../../nhl/js/ComboBox.js'></script>\r\n" +
             "\t<script language='javascript' src='../../NHL/js/player_profile.js'></script>")]),
        new(@"fe\nhl\html\draft_round.html",
        [new("\t<script language='javascript' src='../../NHL/js/player_profile.js'></script>",
             "\t<script language='javascript' src='../../nhl/js/ComboBox.js'></script>\r\n" +
             "\t<script language='javascript' src='../../NHL/js/player_profile.js'></script>")]),
        // "View Rosters" fills its grid through the Dynasty general manager (GMManagerInterface),
        // which only exists in Dynasty. In Season, Playoffs and Tournaments the page script stopped
        // and the menu stayed locked. Without a general manager the page now uses the game's plain
        // roster grid functions (the ones the page used before Dynasty existed, still in the EXE)
        // with the team chosen in the page's team list.
        new(@"fe\nhl\js\view_rosters_interface.js",
        [new("var oGMManagerInterface = oGameManager.GMManagerInterface;\r\n",
             "var oGMManagerInterface = oGameManager.GMManagerInterface;\r\n" +
             "function SeasonRosterSource() { this.UserTeam = -1; }\r\n" +
             "SeasonRosterSource.prototype.InitProgressGrid = function(homeAway, position, grid) { oGameManager.InitRosterGrid(position, grid); };\r\n" +
             "SeasonRosterSource.prototype.FillProgressGrid = function(homeAway, team, position, grid) { oGameManager.FillRosterGrid(drpTeam.value, position, grid); };\r\n" +
             "SeasonRosterSource.prototype.RefreshProgressGrid = function(position, grid) { oGameManager.RefreshRosterGrid(position, grid); };\r\n" +
             "if (oGMManagerInterface == null) { oGMManagerInterface = new SeasonRosterSource(); }\r\n")]),
        // Image paths in the shared constants still named NHL 2003 folders (images/icons, pogs,
        // logos) that NHL 2004 never shipped; its pictures lie in images2. The game reports player
        // states with the old short names (INJU.gif, HOTT.gif, HUMAN.gif, ...): ImsIconSrc maps
        // them to the 2004 icons. Seen as broken pictures in the season calendar (human-controlled
        // teams), team streaks, trade offers and the line editor's health column.
        new(@"fe\nhl\js\constants.js",
        [
            new("sICON_PATH\t\t\t\t= \"../images/icons/\";\r\n", "sICON_PATH\t\t\t\t= \"../images2/common/\";\r\n"),
            new("sHERO_ICON \t\t\t\t= \"hero.gif\";\r\n", "sHERO_ICON \t\t\t\t= \"icon_hero.gif\";\r\n"),
            new("sBIG_SHOOTER_ICON\t\t= \"bigs.gif\";\r\n", "sBIG_SHOOTER_ICON\t\t= \"icon_shooter.gif\";\r\n"),
            new("sBIG_HITTER_ICON\t\t= \"bigh.gif\";\r\n", "sBIG_HITTER_ICON\t\t= \"icon_hitter.gif\";\r\n"),
            new("sSNIPER_ICON\t\t\t= \"snip.gif\";\r\n", "sSNIPER_ICON\t\t\t= \"icon_sniper.gif\";\r\n"),
            new("sPOGS_PATH\t\t\t\t= \"../images/pogs/\";\r\n", "sPOGS_PATH\t\t\t\t= \"../images2/logos/\";\r\n"),
            new("sLOGOS_PATH\t\t\t\t= \"../images/logos/\";\r\n", "sLOGOS_PATH\t\t\t\t= \"../images2/logos/\";\r\n"),
            new("sHUMAN_ICON\t\t\t\t= \"human.gif\";\r\n", "sHUMAN_ICON\t\t\t\t= \"../widgets/cpu_user_icon01.gif\";\r\n"),
            new("sCPU_ICON\t\t\t\t= \"cpu.gif\";\r\n",
                "sCPU_ICON\t\t\t\t= \"../widgets/cpu_user_icon00.gif\";\r\n" +
                "var aIMS_ICONS = { HERO: \"icon_hero\", HERO_FI: \"icon_hero\", HERO_FR: \"icon_hero\", BIGS: \"icon_shooter\", BIGH: \"icon_hitter\",\r\n" +
                "\tSNIP: \"icon_sniper\", HOTT: \"icon_hot\", COLD: \"icon_cold\", INJU: \"icon_injured\", SICK: \"icon_sick\", SUSP: \"icon_suspended\",\r\n" +
                "\tTIRD: \"icon_tired\", MALY: \"icon_hurt\", HUMAN: \"../widgets/cpu_user_icon01\", COMPUTER: \"../widgets/cpu_user_icon00\" };\r\n" +
                "function ImsIconSrc(sName)\r\n{\r\n" +
                "\tvar sKey = String(sName == null ? \"\" : sName).toUpperCase().replace(/\\.GIF$/, \"\");\r\n" +
                "\treturn aIMS_ICONS[sKey] ? sICON_PATH + aIMS_ICONS[sKey] + \".gif\" : sTRANSPARENT_IMG;\r\n}\r\n"),
        ]),
        new(@"fe\nhl\js\edit_lines_interface.js",
        [new("sICON_PATH + oPlayerInfo.sIMSLogo;", "ImsIconSrc(oPlayerInfo.sIMSLogo);")]),
        new(@"fe\nhl\js\trade_offer_interface.js",
        [new("\"../images/icons/\" + oPlayerInfo.sIMSLogo;", "ImsIconSrc(oPlayerInfo.sIMSLogo);", All: true)]),
        new(@"fe\nhl\js\team_streaks_interface.js",
        [new("sHTML +=\"<img src=\\\"\" +  sIMSSrc + \"\\\"", "sHTML +=\"<img src=\\\"\" +  ImsIconSrc(sIMSSrc) + \"\\\"", All: true)]),
        // After a simulation Dynasty Central reads the selected calendar day. When the calendar shows
        // another month than the current date (so no day is selected), the script stopped with
        // "children of null" before its season-rollover step (Sept 30 -> Oct 8) and the
        // "Simulating ..." box stayed up for good. Without a selected day the play/sim-day buttons
        // are now just hidden and the rollover goes on.
        new(@"fe\nhl\js\dynasty_central_interface.js",
        [new("\t\tvar oDiv = document.all[sSelectedDay];\r\n\t\r\n\t\tif (!oDiv.children(4).src.match(\"transparent\")",
             "\t\tvar oDiv = document.all[sSelectedDay];\r\n\t\r\n\t\tif (oDiv && !oDiv.children(4).src.match(\"transparent\")"),
         // At the season rollover the calendar redraws the month it shows. If that was not the
         // current month, the new season's calendar stayed on last year's October, without games.
         // The view now moves to the current date first.
         new("\t*/\r\n\tclearCalendar();\r\n\tupdateCalendar();\r\n\tOnSimCompleted();",
             "\t*/\r\n\tOnNextGameChanged();\r\n\tclearCalendar();\r\n\tupdateCalendar();\r\n\tOnSimCompleted();")]),
        new(@"fe\nhl\js\dhtml_library.js", GuardedImageSwaps()),
        new(@"fe\nhl\js\player_stats_interface.js", GuardedImageSwaps()),
        // An unused style still pointed at an NHL 2003 install under C:\Program Files. The empty
        // frame_b layers covered the music player (FrameBHeight).
        new(@"fe\COMMON\css\main_menu.css",
        [new("url('C:/Program Files/EA SPORTS/NHL 2003/fe/COMMON/images/framework/transparent.gif')",
             "url('../images/framework/transparent.gif')"),
         FrameBHeight("frame_b"), FrameBHeight("frame_b1"), FrameBHeight("frame_b2"),
         // The X (quit, 43x59 at y 0) lay under top_cmds_box (z-index 4 from y 30), the invisible box of the
         // online logout link: its lower half took the clicks (player report 28.12.2026, "the X is hard to hit").
         new("#btn_quit\r\n{\r\n\tz-index: \t3;", "#btn_quit\r\n{\r\n\tz-index: \t5;")]),
        // The news ticker asked EA's servers (long gone) for headlines. Offline the host URL is
        // undefined and the request went to "undefinedundefinedeaso/...". Without a host the
        // request is now skipped; the ticker stays empty as it did whenever the server failed.
        new(@"fe\COMMON\js\dcr_request.js",
        [new(
            "\tvar hostName = System.getHostURL() ;\r\n",
            "\tvar hostName = System.getHostURL() ;\r\n" +
            "\tif (typeof hostName != \"string\" || hostName.indexOf(\"http\") != 0) { return \"\"; };\r\n"
        )]),
        // Leftovers from NHL 2003 point at images that were never shipped. The elements are hidden
        // or get their real picture at run time; they now start with the game's transparent image.
        new(@"fe\COMMON\html\main_menu.html",
        [
            new("src=\"../images/framework/sim_game_nml.gif\"", "src=\"../../nhl/images/background/transparent.gif\""),
            new("\t\t\t\t aranimImgs[idx].src\t\t= \"../images/framework/2003ani_\" + idx + \".gif\";\r\n", ""),
            new("<img id=\"screen_bg\"src=\"../images2/backgrounds/main_menu_background_right.jpg\"",
             "<img id=\"screen_bg\" src=\"../../nhl/images/background/transparent.gif\""),
            new("top: 81px;\" src=\"../../nhl/images2/backgrounds/main_menu_background_right.jpg\"",
             "top: 81px;\" src=\"../../nhl/images/background/transparent.gif\""),
            // The tooltip line beside the X is a read-only textarea that blurs itself when focused; a click
            // still left its text caret blinking as a silver line (player report 28.12.2026). It can no longer
            // take the focus.
            new("<textarea tabindex=-1 hidefocus  rows=\"2\" id=\"tool_tip_box\"", "<textarea tabindex=-1 hidefocus unselectable=\"on\" onmousedown=\"return false;\" rows=\"2\" id=\"tool_tip_box\""),
        ]),
        // Options > Display: the game's resolution list (640x480 .. 1600x1200) has no effect, since
        // d3d8.dll renders matches at the size set in the launcher (patches.cpp, GameResolution).
        // The list is replaced by a greyed note.
        // Elitserien, SM-liiga and DEL share screen 1301 ("EliteCentral"), whose title is
        // International_Central.swf. EA shipped their own titles but never used them.
        new(@"fe\nhl\js\franchise_central_interface.js",
        [
            new("function initPage()\r\n{\r\n\t// skin the page\r\n\tdoSkin();\r\n",
                "function initPage()\r\n{\r\n\t// skin the page\r\n\tdoSkin();\r\n" +
                "\tvar sEliteTitle = {8: \"Elitserien_Central.swf\", 9: \"SM_Liiga_Central.swf\", 10: \"DEL_Central.swf\"}[oLeagueServer.LeagueType];\r\n" +
                "\tif (sEliteTitle) System.GUI.setTitleMovie(sEliteTitle);\r\n" +
                "\tsetTimeout(function () { try { date.innerText = getCurrentDate(); } catch (e) { } }, 0);\r\n"),
            // The header date was only set while the player's team had a game coming up; without one
            // (eliminated from the playoffs) it kept an old date. Refresh it after every simulation.
            new("function OnSimCompleted()\r\n{\r\n",
                "function OnSimCompleted()\r\n{\r\n\tsetTimeout(function () { try { date.innerText = getCurrentDate(); } catch (e) { } }, 300);\r\n"),
        ]),
        new(@"fe\nhl\js\display_options_interface.js",
        [
            new("\taComboBox = new ComboBox(\"drpResolution\",\t120, 232, 170, 19, 120, \"divResolution\");",
                "\tdivResolution.innerHTML = \"<span class='labelText' style='position:absolute;top:120px;left:232px;width:260px;text-align:left;color:#8a9bb0;'>\" +\r\n" +
                "\t\t\"SET IN STEEL BLADES LAUNCHER</span>\";"),
            new("function initGameResolution()\r\n{\r\n", "function initGameResolution()\r\n{\r\n\treturn;\r\n"),
            new("\tthis.ResolutionChanged = function () { drpResolution.Selected = oGameData.Resolution; };",
                "\tthis.ResolutionChanged = function () { };"),
        ]),
        new(@"fe\nhl\html\display_options.html",
        [
            new("System.GUI.setToolTip(nhlMsg('HELP_DISPLAY_GAMERES'))",
                "System.GUI.setToolTip('Steel Blades shows matches at the resolution chosen in its launcher (Settings).')"),
        ]),
        // The main menu's buttons (and the profile card's) found their parts by child position:
        // document.body.childNodes(0) had to be the <span>, its childNodes(0) the table, and so on. If
        // the browser keeps the line break before the <span> as a text node, the first child is that
        // text node and line 301 (oBtn.childNodes(0)) stops the button script; the menu no longer
        // responds (player report 31.12.2026, 1.1.2 at 3840x2160). The parts are now looked up by tag and
        // table cell, the same elements in every case. Same lookup in DoInit.
        new(@"fe\COMMON\htc\button\EAHTML_button.htc",
        [
            new(" var root = System.getInstallFolder();\r\n",
                " var root = System.getInstallFolder();\r\n" +
                "\r\n" +
                "// Steel Blades: the button's parts by tag and table cell, not by child position.\r\n" +
                "function sbFindParts(){\r\n" +
                "    oBtn      = document.body.getElementsByTagName(\"SPAN\")[0];\r\n" +
                "    oBtnFrame = oBtn.getElementsByTagName(\"TABLE\")[0];\r\n" +
                "    var cells = oBtnFrame.rows[0].cells;\r\n" +
                "    oBtnLeft  = cells[0].getElementsByTagName(\"IMG\")[0];\r\n" +
                "    oBtnRight = cells[2].getElementsByTagName(\"IMG\")[0];\r\n" +
                "    oBtnBody  = cells[1];\r\n" +
                "};\r\n"),
            new("    oBtn\t\t\t      = document.body.childNodes(0);\r\n" +
                "    oBtnFrame\t\t\t  = oBtn.childNodes(0);\r\n" +
                "    oBtnLeft        = oBtnFrame.childNodes(0).childNodes(0).childNodes(0).childNodes(0);\r\n" +
                "    oBtnRight       = oBtnFrame.childNodes(0).childNodes(0).childNodes(2).childNodes(0);\r\n" +
                "    oBtnBody        = oBtnFrame.childNodes(0).childNodes(0).childNodes(1);\r\n",
                "    sbFindParts();\r\n"),
            new("  \toBtn\t\t\t      = document.body.childNodes(0);\r\n" +
                "    oBtnFrame\t\t\t  = oBtn.childNodes(0);\r\n" +
                "  oBtnBody        = oBtnFrame.childNodes(0).childNodes(0).childNodes(1);\r\n",
                "  sbFindParts();\r\n"),
        ]),
        // The left navigation (main menu and every hub screen) found its parts by child position too, and
        // it counted on the text nodes Internet Explorer keeps between the pictures and texts of an item:
        // childNodes[0], [2], [4], [6]. With one node more or less the menu stops in Reset() and the
        // screen never finishes loading (shown with tools/scripts/wsinject.py leftnav-old). Every part
        // has an id, so sbKid(node, position) returns the part EA's code means at that position by id,
        // and sbSub(item) the item's sub menu. All on existing lines: the line numbers stay EA's.
        new(@"fe\COMMON\htc\left_nav\left_nav.htc",
        [
            new("bod.childNodes[start]", "docAll[\"nav_item_\" + (start / 2)]"),
            new(@"\b(\w+)\.nextSibling\b", "sbSub($1)", Regex: true),
            new(@"(sbSub\(\w+\))\.childNodes\[(\w+)\]\.childNodes\[(\w+)\]", "sbKid(sbKid($1, $2), $3)", Regex: true),
            new(@"(sbSub\(\w+\)|\b\w+)\.childNodes\[(\w+)\]", "sbKid($1, $2)", Regex: true),
            new("\t\t\tfunction clear()",
                "\t\t\tfunction sbSub(node) { return docAll[node.id + \"_sub\"]; }; " +
                "function sbKid(node, at) { var id = node.id; " +
                "if (/_btn$/.test(id)) return docAll[id + (at == 0 ? \"_img\" : \"_txt\")]; " +
                "if (/_sub$/.test(id)) return docAll[at == 0 ? id + \"_bg\" : id + \"_\" + (at - 2) + \"_btn\"]; " +
                "return docAll[id + (at == 0 ? \"_bg\" : at == 2 ? \"_fgTxt\" : at == 4 ? \"_bgTxt\" : \"_arw\")]; }; function clear()"),
        ]),
    ];

    private static OverlayFile Patch(Workspace ws, string path, Edit[] edits)
    {
        var original = Path.Combine(ws.BaseDir, path);
        var text = Encoding.Latin1.GetString(File.ReadAllBytes(original));
        foreach (var (old, @new, all, regex) in edits)
        {
            if (regex)
            {
                // Every match, left to right; the pattern must fit at least once.
                var replaced = System.Text.RegularExpressions.Regex.Replace(text, old, @new);
                if (replaced == text)
                    throw new InvalidOperationException($"Front-end fix for '{path}' does not fit the base files: pattern '{old}' not found.");
                text = replaced;
                continue;
            }
            if (all)
            {
                if (text.IndexOf(old, StringComparison.OrdinalIgnoreCase) < 0)
                    throw new InvalidOperationException($"Front-end fix for '{path}' does not fit the base files: '{old}' not found.");
                text = text.Replace(old, @new, StringComparison.OrdinalIgnoreCase);
                continue;
            }
            int at = text.IndexOf(old, StringComparison.Ordinal);
            if (at < 0 || text.IndexOf(old, at + 1, StringComparison.Ordinal) >= 0)
                throw new InvalidOperationException($"Front-end fix for '{path}' does not fit the base files: '{old.Trim()}' must occur exactly once.");
            text = string.Concat(text.AsSpan(0, at), @new, text.AsSpan(at + old.Length));
        }
        return new OverlayFile(path, Encoding.Latin1.GetBytes(text), "steelblades:front-end fix");
    }

    /// <summary>
    /// EA's setup registered the HTML front end's COM servers system-wide with regsvr32.
    /// This side-by-side manifest makes the same classes and type libraries known to
    /// nhl2004.exe only, without any registry entries, so each profile stays self-contained.
    /// It has no trustInfo section on purpose: the game keeps its legacy registry virtualization.
    /// The IDs come from the REGISTRY and TYPELIB resources of the two DLLs and the EXE.
    /// miscStatus mirrors the registered MiscStatus 131473 (0x20191). Without it the HTML view
    /// never in-place activates the controls; the intro movie then has no window, its end
    /// notification is lost and the game waits on the intro page forever.
    /// </summary>
    public const string FrontEndComManifest = """
        <?xml version="1.0" encoding="UTF-8" standalone="yes"?>
        <assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
          <assemblyIdentity type="win32" name="SteelBlades.NHL2004" version="1.4.0.0" processorArchitecture="x86"/>
          <file name="nhl2004.exe">
            <typelib tlbid="{EAC7C712-8057-4741-A40F-A7A3C4F7D9BB}" version="1.0" helpdir=""/>
          </file>
          <file name="BrowserEngine_pc_z.dll">
            <typelib tlbid="{B1B6F34F-E7AE-461E-B817-7626BD03176B}" version="1.0" helpdir=""/>
            <comClass clsid="{1F3E701C-B3A4-4F47-98B1-697801822E5B}" threadingModel="Apartment" miscStatus="recomposeonresize,cantlinkinside,insideout,activatewhenvisible,setclientsitefirst" tlbid="{B1B6F34F-E7AE-461E-B817-7626BD03176B}" progid="BrowserEngine.FEBrowserEngine.1" description="FEBrowserEngine Class"/>
          </file>
          <file name="becontrols_pc_z.dll">
            <typelib tlbid="{0B96BDDA-034D-4168-A273-3A2537360F28}" version="1.0" helpdir=""/>
            <comClass clsid="{8CE6A429-6651-4923-891F-F40770651E00}" threadingModel="Apartment" miscStatus="recomposeonresize,cantlinkinside,insideout,activatewhenvisible,setclientsitefirst" tlbid="{0B96BDDA-034D-4168-A273-3A2537360F28}" progid="BEControls.BEDataGrid.1" description="BEDataGrid Class"/>
            <comClass clsid="{545409E7-6BAF-42F8-BDDB-2FE1438055D1}" threadingModel="Apartment" miscStatus="recomposeonresize,cantlinkinside,insideout,activatewhenvisible,setclientsitefirst" tlbid="{0B96BDDA-034D-4168-A273-3A2537360F28}" progid="BEControls.BEHWND.1" description="BEHWND Class"/>
            <comClass clsid="{86C00171-178A-4F5B-B823-21ADACEA88FB}" threadingModel="Apartment" miscStatus="recomposeonresize,cantlinkinside,insideout,activatewhenvisible,setclientsitefirst" tlbid="{0B96BDDA-034D-4168-A273-3A2537360F28}" progid="BEControls.NhlButton.1" description="NhlButton Class"/>
            <comClass clsid="{A656E343-CDF7-4BB3-BE94-2FBB1D993BD0}" threadingModel="Apartment" miscStatus="recomposeonresize,cantlinkinside,insideout,activatewhenvisible,setclientsitefirst" tlbid="{0B96BDDA-034D-4168-A273-3A2537360F28}" progid="BEControls.NhlComboBox.1" description="NhlComboBox Class"/>
            <comClass clsid="{F39B29F8-5DC5-4E9D-A635-A647AC82DF2C}" threadingModel="Apartment" miscStatus="recomposeonresize,cantlinkinside,insideout,activatewhenvisible,setclientsitefirst" tlbid="{0B96BDDA-034D-4168-A273-3A2537360F28}" progid="BEControls.NHLMovie.1" description="NHLMovie Class"/>
          </file>
          <application xmlns="urn:schemas-microsoft-com:asm.v3">
            <windowsSettings>
              <dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true/pm</dpiAware>
              <dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2, PerMonitor</dpiAwareness>
            </windowsSettings>
          </application>
        </assembly>
        """;
}
