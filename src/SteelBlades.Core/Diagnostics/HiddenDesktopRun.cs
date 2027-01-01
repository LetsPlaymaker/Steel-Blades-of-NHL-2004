using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using static SteelBlades.Core.Diagnostics.Native;

namespace SteelBlades.Core.Diagnostics;

/// <summary>
/// Runs a program on a separate, never-shown Win32 desktop at below-normal priority, so tests
/// never appear on the user's screen or take input focus. Windows created by the program
/// belong to that desktop only.
/// </summary>
public sealed class HiddenDesktopRun : IDisposable
{
    private readonly IntPtr _desktop;
    private readonly IntPtr _processHandle;
    public string DesktopName { get; }
    public Process Process { get; }

    private HiddenDesktopRun(IntPtr desktop, IntPtr processHandle, string name, Process process)
    {
        _desktop = desktop;
        _processHandle = processHandle;
        DesktopName = name;
        Process = process;
    }

    public static HiddenDesktopRun Start(string exePath, string workingDir, string arguments = "")
    {
        var name = "SteelBladesTest_" + Environment.ProcessId;
        var desk = CreateDesktopW(name, IntPtr.Zero, IntPtr.Zero, 0, GENERIC_ALL, IntPtr.Zero);
        if (desk == IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error(), "CreateDesktop failed");
        var si = new STARTUPINFO { cb = Marshal.SizeOf<STARTUPINFO>(), lpDesktop = @"WinSta0\" + name };
        var cmd = $"\"{exePath}\" {arguments}".TrimEnd();
        // Below normal, so a test never slows what the user is doing. STEELBLADES_TEST_PRIORITY=normal is for a
        // machine that other work keeps at full load (the user allowed it): below normal the game then gets
        // so little time that its audio start times out and the window counts as hung.
        uint priority = Environment.GetEnvironmentVariable("STEELBLADES_TEST_PRIORITY") == "normal" ? 0x20u : BELOW_NORMAL_PRIORITY_CLASS;
        if (!CreateProcessW(null, cmd, IntPtr.Zero, IntPtr.Zero, false,
                priority | CREATE_UNICODE_ENVIRONMENT, IntPtr.Zero, workingDir, ref si, out var pi))
        {
            var err = Marshal.GetLastWin32Error();
            CloseDesktop(desk);
            throw new Win32Exception(err, "CreateProcess failed");
        }
        CloseHandle(pi.hThread);
        return new HiddenDesktopRun(desk, pi.hProcess, name, Process.GetProcessById(pi.dwProcessId));
    }

    /// <summary>Waits for the process; returns its exit code, or null on timeout.</summary>
    public int? WaitForExit(int milliseconds)
    {
        if (WaitForSingleObject(_processHandle, (uint)milliseconds) != 0) return null;
        GetExitCodeProcess(_processHandle, out var code);
        return unchecked((int)code);
    }

    public bool HasExited => WaitForSingleObject(_processHandle, 0) == 0;

    public sealed record WindowInfo(IntPtr Handle, int ProcessId, string Class, string Title, bool Visible);

    /// <summary>Top-level windows on the hidden desktop (all of them belong to the test).</summary>
    public List<WindowInfo> Windows()
    {
        var list = new List<WindowInfo>();
        EnumDesktopWindows(_desktop, (h, _) =>
        {
            var t = new char[512];
            var c = new char[256];
            int tl = GetWindowTextW(h, t, t.Length), cl = GetClassNameW(h, c, c.Length);
            GetWindowThreadProcessId(h, out var pid);
            list.Add(new WindowInfo(h, (int)pid, new string(c, 0, cl), new string(t, 0, tl), IsWindowVisible(h)));
            return true;
        }, IntPtr.Zero);
        return list;
    }

    public string DescribeWindows()
    {
        var sb = new StringBuilder();
        foreach (var w in Windows().Where(w => w.ProcessId == Process.Id))
        {
            sb.AppendLine($"  window class='{w.Class}' title='{w.Title}' visible={w.Visible}");
            EnumChildWindows(w.Handle, (h, _) =>
            {
                var t = new char[2048];
                var c = new char[256];
                int tl = GetWindowTextW(h, t, t.Length), cl = GetClassNameW(h, c, c.Length);
                var text = new string(t, 0, tl).ReplaceLineEndings(" | ");
                sb.AppendLine($"      child class='{new string(c, 0, cl)}' visible={IsWindowVisible(h)}" + (tl > 0 ? $" text='{text}'" : ""));
                return true;
            }, IntPtr.Zero);
        }
        return sb.ToString();
    }

    /// <summary>Saves an image of every visible window of the test process (BMP files).</summary>
    public List<string> CaptureWindows(string pathPrefix) =>
        WindowCapture.CaptureAll(_desktop, Windows().Where(w => w.ProcessId == Process.Id && w.Visible), pathPrefix);

    public void Dispose()
    {
        try { if (!HasExited) { Process.Kill(); WaitForExit(5000); } }
        catch (InvalidOperationException) { }
        Process.Dispose();
        CloseHandle(_processHandle);
        CloseDesktop(_desktop);
    }
}
