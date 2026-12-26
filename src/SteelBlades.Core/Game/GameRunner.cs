using System.Diagnostics;

namespace SteelBlades.Core.Game;

public sealed record RunResult(int ExitCode, TimeSpan Runtime);

/// <summary>Starts nhl2004.exe of a profile and waits for it to end.</summary>
public static class GameRunner
{
    public static Process Start(string gameDir, string? serial)
    {
        var exe = Path.Combine(gameDir, "nhl2004.exe");
        if (!File.Exists(exe)) throw new FileNotFoundException("Game executable missing.", exe);
        GameRegistry.Apply(gameDir, serial);
        var psi = new ProcessStartInfo(exe)
        {
            WorkingDirectory = gameDir,
            UseShellExecute = false,
        };
        return Process.Start(psi) ?? throw new InvalidOperationException("Process did not start.");
    }

    public static RunResult Wait(Process p)
    {
        p.WaitForExit();
        return new RunResult(p.ExitCode, p.ExitTime - p.StartTime);
    }
}
