using System.Globalization;
using System.IO;

namespace SteelBlades.Launcher;

/// <summary>
/// How long a game start took on this PC, from the click on PLAY (profile check included) to the game's
/// window (work\start-seconds.txt): the PLAY button's fill follows it. Starts vary (disk cache), so the
/// newest one counts two thirds.
/// </summary>
internal static class LaunchSeconds
{
    private const double Default = 6;

    private static string FilePath(string workspace) => Path.Combine(workspace, "start-seconds.txt");

    public static double Load(string workspace)
    {
        // launch-seconds.txt of test packages before 28.12.2026 counted from the process start only
        try { File.Delete(Path.Combine(workspace, "launch-seconds.txt")); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        try
        {
            return File.Exists(FilePath(workspace))
                   && double.TryParse(File.ReadAllText(FilePath(workspace)).Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out var s)
                   && s is >= 0.5 and <= 60 ? s : Default;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return Default; }
    }

    public static void Save(string workspace, double expected, double measured)
    {
        double next = Math.Clamp(expected / 3 + measured * 2 / 3, 0.5, 60);
        try { File.WriteAllText(FilePath(workspace), next.ToString("0.00", CultureInfo.InvariantCulture)); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }
}
