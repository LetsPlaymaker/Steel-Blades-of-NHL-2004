using System.Globalization;
using System.Text;
using System.Text.Json;

namespace SteelBlades.Core.Game;

/// <summary>
/// The player's settings for the Steel Blades layer (display, input), kept in the workspace
/// (<c>launcher.json</c>) because profiles are rebuilt. Before each start they are written as
/// <c>steelblades.ini</c> next to the renderer DLL, which reads them (display.cpp, gamepad.cpp).
/// </summary>
public sealed class GameSettings
{
    public const string FileName = "launcher.json";
    public const string IniName = "steelblades.ini";

    public bool Fullscreen { get; set; } = true;
    /// <summary>0 = monitor resolution (fullscreen) or 4:3 at monitor height (window).</summary>
    public int Width { get; set; }
    public int Height { get; set; }
    /// <summary>Hor+ widescreen; off = original 4:3 picture with borders.</summary>
    public bool Widescreen { get; set; } = true;
    public bool VSync { get; set; } = true;
    /// <summary>Frame limit, 0 = none (with VSync: the monitor's refresh rate).</summary>
    public int FpsLimit { get; set; }
    /// <summary>Picture upgrades (d3d8.dll gfx.cpp): multisample anti-aliasing 0/2/4/8, anisotropic
    /// filtering 0/4/8/16, sharpening 0..100 %, bloom (glow of the brightest parts).</summary>
    public int Antialiasing { get; set; } = 4;
    public int Anisotropy { get; set; } = 16;
    public int Sharpen { get; set; } = 40;
    public bool Bloom { get; set; }
    /// <summary>Supersampling, internal resolution in percent of each side (fullscreen): 100 off, 150, 200.</summary>
    public int Supersample { get; set; } = 100;
    public static readonly int[] SupersampleChoices = [100, 150, 200];
    public static readonly int[] AntialiasingChoices = [0, 2, 4, 8];
    public static readonly int[] AnisotropyChoices = [0, 4, 8, 16];
    public static readonly int[] SharpenChoices = [0, 25, 40, 70];
    /// <summary>HD ice from NHL 06/07 (IceImport; d3d8.dll hdfiles.cpp opens the HD arena.viv). Only with an imported disc.</summary>
    public bool HdIce { get; set; } = true;
    /// <summary>Sticks and skates from NHL 07/06 (EquipmentImport; hdfiles.cpp opens the new jerseys.viv). Only with an imported disc.</summary>
    public bool HdEquipment { get; set; } = true;
    /// <summary>The German arena announcer of NHL 06/07 (RinkSpeechImport; hdfiles.cpp opens its bank). Only with an imported disc.</summary>
    public bool GermanAnnouncer { get; set; }
    /// <summary>NHL 2004's English arena announcer with the names of NHL 06/07 (same voice; RinkSpeechImport.RunEnglish07). German wins if both are set.</summary>
    public bool English07Announcer { get; set; }
    /// <summary>Colour style of the match picture, not the HUD (gfx.cpp): 0 original, 1 TV broadcast (more contrast, cooler ice), 2 vivid.</summary>
    public int ColorStyle { get; set; }
    /// <summary>Xbox/XInput pads through the gamepad bridge.</summary>
    public bool XInputBridge { get; set; } = true;
    /// <summary>Start at the main menu: no intro movie, license, title and cameo clip.</summary>
    public bool SkipIntros { get; set; }
    /// <summary>Launcher language: "de", "en", or empty until the first start picks the system's.</summary>
    public string Language { get; set; } = "";
    /// <summary>The score clock in a match: "nhl04" (NHL 2004's own) or one taken from the discs,
    /// "nhl05", "nhl06", "nhl07" (d3d8.dll draws it, both profiles; see ScoreboardImport).</summary>
    public string ScoreClock { get; set; } = "nhl04";
    public static readonly string[] ScoreClocks = ["nhl04", "nhl05", "nhl06", "nhl07"];

    // ---- Steel Blades only (the d3d8.dll reads them only in the Steel Blades profile)

    /// <summary>Colour of the shot arrow: red (as in the original), yellow, green, blue, black.</summary>
    public string ArrowColor { get; set; } = "red";
    public static readonly string[] ArrowColors = ["red", "yellow", "green", "blue", "black"];
    /// <summary>Opacity of the score board in a match, in percent.</summary>
    public int ScoreboardOpacity { get; set; } = 55;
    /// <summary>Camera in a fight: "bos" (Blades of Steel: a fixed side view in a blue frame with
    /// the POWER display) or "nhl" (NHL 2004's own moving fight camera with energy bars).</summary>
    public string FightCamera { get; set; } = "bos";
    public static readonly string[] FightCameras = ["bos", "nhl"];
    /// <summary>Fights: 0 off, 1 as in NHL 2004, 2 more often, 3 very often.</summary>
    public int Fights { get; set; } = 1;
    /// <summary>Strength of a computer fighter, 1..7 (d3d8.dll: its block chance and attack rate).</summary>
    public int FightAi { get; set; } = 3;
    /// <summary>Penalty after a fight: 0 both fighters (as in NHL 2004), 1 only the loser
    /// (Blades of Steel), 2 none.</summary>
    public int FightPenalty { get; set; } = 1;
    /// <summary>Tempo: 0 as in NHL 2004, 1 arcade, 2 turbo (the game's speed, acceleration,
    /// burst, hit power and fatigue sliders).</summary>
    public int Tempo { get; set; } = 1;
    public bool Offside { get; set; }
    public bool Icing { get; set; }
    /// <summary>Period length in minutes (the game's 5..20).</summary>
    public int PeriodMinutes { get; set; } = 5;
    /// <summary>Other penalties (fouls), the game's 0..5.</summary>
    public int Penalties { get; set; } = 1;
    /// <summary>Tie after regulation, the game's list: 0 continuous OT, 1 shootout, 2 OT and
    /// shootout, 3 single OT 4 on 4, 4 single OT 5 on 5, 5 none.</summary>
    public int TieBreak { get; set; } = 1;

    private static readonly JsonSerializerOptions Json = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
    };

    public static GameSettings Load(string workspaceRoot)
    {
        var path = Path.Combine(workspaceRoot, FileName);
        try
        {
            return File.Exists(path) ? JsonSerializer.Deserialize<GameSettings>(File.ReadAllText(path), Json) ?? new() : new();
        }
        catch (JsonException)
        {
            return new GameSettings();  // damaged file: defaults, overwritten on the next save
        }
    }

    public void Save(string workspaceRoot)
    {
        Directory.CreateDirectory(workspaceRoot);
        var path = Path.Combine(workspaceRoot, FileName);
        File.WriteAllText(path + ".tmp", JsonSerializer.Serialize(this, Json));
        File.Move(path + ".tmp", path, overwrite: true);
    }

    public string ToIni()
    {
        var i = CultureInfo.InvariantCulture;
        var sb = new StringBuilder();
        sb.AppendLine("; Written by the Steel Blades launcher before every start; change the settings there.");
        // For the log of d3d8.dll (envlog.cpp): which launcher started the game.
        var entry = System.Reflection.Assembly.GetEntryAssembly()?.GetName();
        sb.AppendLine("[about]");
        sb.AppendLine(i, $"launcher={entry?.Name} {entry?.Version}");
        sb.AppendLine("[display]");
        sb.AppendLine(i, $"fullscreen={(Fullscreen ? 1 : 0)}");
        sb.AppendLine(i, $"width={Math.Max(0, Width)}");
        sb.AppendLine(i, $"height={Math.Max(0, Height)}");
        sb.AppendLine(i, $"widescreen={(Widescreen ? 1 : 0)}");
        sb.AppendLine(i, $"vsync={(VSync ? 1 : 0)}");
        sb.AppendLine(i, $"fps={Math.Max(0, FpsLimit)}");
        sb.AppendLine(i, $"aa={Math.Clamp(Antialiasing, 0, 8)}");
        sb.AppendLine(i, $"af={Math.Clamp(Anisotropy, 0, 16)}");
        sb.AppendLine(i, $"sharpen={Math.Clamp(Sharpen, 0, 100)}");
        sb.AppendLine(i, $"bloom={(Bloom ? 40 : 0)}");
        sb.AppendLine(i, $"supersample={Math.Clamp(Supersample, 100, 200)}");
        sb.AppendLine(i, $"clock={(ScoreClocks.Contains(ScoreClock) ? ScoreClock : "nhl04")}");
        sb.AppendLine(i, $"grade={Math.Clamp(ColorStyle, 0, 2)}");
        sb.AppendLine("[hd]");
        sb.AppendLine(i, $"arena={(HdIce ? 1 : 0)}");
        sb.AppendLine(i, $"equipment={(HdEquipment ? 1 : 0)}");
        sb.AppendLine(i, $"speech-de={(GermanAnnouncer ? 1 : 0)}");
        sb.AppendLine(i, $"speech-en07={(English07Announcer && !GermanAnnouncer ? 1 : 0)}");
        sb.AppendLine("[input]");
        sb.AppendLine(i, $"xinput={(XInputBridge ? 1 : 0)}");
        sb.AppendLine("[steelblades]");
        sb.AppendLine(i, $"arrow={(ArrowColors.Contains(ArrowColor) ? ArrowColor : "red")}");
        sb.AppendLine(i, $"scoreboard={Math.Clamp(ScoreboardOpacity, 10, 100)}");
        sb.AppendLine(i, $"fightcam={(FightCameras.Contains(FightCamera) ? FightCamera : "bos")}");
        // the game's rule values (oGameData); "very often" also raises the fight rate (d3d8.dll)
        int fights = Math.Clamp(Fights, 0, 3);
        sb.AppendLine("[rules]");
        sb.AppendLine(i, $"fighting={(fights == 0 ? 0 : fights == 1 ? 2 : 3)}");
        sb.AppendLine(i, $"fightboost={(fights == 3 ? 1 : 0)}");
        sb.AppendLine(i, $"fightai={Math.Clamp(FightAi, 0, 7)}");
        sb.AppendLine(i, $"fightpenalty={Math.Clamp(FightPenalty, 0, 2)}");
        sb.AppendLine(i, $"tempo={Math.Clamp(Tempo, 0, 2)}");
        sb.AppendLine(i, $"offside={(Offside ? 1 : 0)}");
        sb.AppendLine(i, $"icing={(Icing ? 1 : 0)}");
        sb.AppendLine(i, $"period={Math.Clamp(PeriodMinutes, 5, 20)}");
        sb.AppendLine(i, $"penalties={Math.Clamp(Penalties, 0, 5)}");
        sb.AppendLine(i, $"tiebreak={Math.Clamp(TieBreak, 0, 5)}");
        return sb.ToString();
    }

    /// <summary>Writes what has to be in place before a start: <c>steelblades.ini</c> and the game's
    /// start page in the registry (<see cref="GameRegistry.SetStartPage"/>).</summary>
    public void WriteIni(string gameDir)
    {
        File.WriteAllText(Path.Combine(gameDir, IniName), ToIni(), Encoding.ASCII);
        GameRegistry.SetStartPage(SkipIntros);
    }
}
