using System.Runtime.InteropServices;

namespace SteelBlades.Core.Diagnostics;

/// <summary>
/// Captures windows of a hidden test desktop into BMP files without showing anything:
/// a helper thread joins that desktop and asks each window to draw itself (PrintWindow).
/// </summary>
public static partial class WindowCapture
{
    public static List<string> CaptureAll(IntPtr desktop, IEnumerable<HiddenDesktopRun.WindowInfo> windows, string pathPrefix)
    {
        var saved = new List<string>();
        Exception? error = null;
        var thread = new Thread(() =>
        {
            try
            {
                // Only a thread without windows or hooks may switch desktops: this fresh thread qualifies.
                if (!SetThreadDesktop(desktop)) throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(), "SetThreadDesktop");
                int i = 0;
                foreach (var w in windows)
                {
                    var file = $"{pathPrefix}-{i++}-{Sanitize(w.Class)}.bmp";
                    if (Capture(w.Handle, file)) saved.Add(file);
                    // Embedded content (HTML view, video) often lives in child windows.
                    var children = new List<IntPtr>();
                    EnumChildWindows(w.Handle, (h, _) => { children.Add(h); return true; }, IntPtr.Zero);
                    foreach (var c in children)
                    {
                        if (!IsWindowVisible(c) || !GetWindowRect(c, out var r) || r.Right - r.Left < 200 || r.Bottom - r.Top < 150) continue;
                        var cls = new char[256];
                        int n = GetClassNameW(c, cls, cls.Length);
                        var childFile = $"{pathPrefix}-{i++}-{Sanitize(new string(cls, 0, n))}.bmp";
                        if (Capture(c, childFile)) saved.Add(childFile);
                    }
                }
            }
            catch (Exception e) { error = e; }
        });
        thread.Start();
        thread.Join();
        if (error is not null) throw error;
        return saved;
    }

    private static string Sanitize(string s) => string.Concat(s.Select(c => char.IsLetterOrDigit(c) ? c : '_'));

    private static bool Capture(IntPtr hwnd, string file)
    {
        if (!GetWindowRect(hwnd, out var r)) return false;
        int w = r.Right - r.Left, h = r.Bottom - r.Top;
        if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return false;

        var screen = GetDC(IntPtr.Zero);
        var mem = CreateCompatibleDC(screen);
        var bmi = new BITMAPINFOHEADER { biSize = 40, biWidth = w, biHeight = -h, biPlanes = 1, biBitCount = 32 };
        var dib = CreateDIBSection(screen, ref bmi, 0, out var bits, IntPtr.Zero, 0);
        var old = SelectObject(mem, dib);
        // WM_PRINT first: the classic HTML view draws itself correctly that way on a desktop
        // without composition; the DWM path is the fallback.
        bool ok = PrintWindow(hwnd, mem, 0) || PrintWindow(hwnd, mem, PW_RENDERFULLCONTENT);
        if (ok)
        {
            var pixels = new byte[w * h * 4];
            Marshal.Copy(bits, pixels, 0, pixels.Length);
            using var fs = File.Create(file);
            using var bw = new BinaryWriter(fs);
            bw.Write((ushort)0x4D42); bw.Write(54 + pixels.Length); bw.Write(0); bw.Write(54);
            bw.Write(40); bw.Write(w); bw.Write(-h); bw.Write((ushort)1); bw.Write((ushort)32);
            bw.Write(0); bw.Write(pixels.Length); bw.Write(2835); bw.Write(2835); bw.Write(0); bw.Write(0);
            bw.Write(pixels);
        }
        SelectObject(mem, old);
        DeleteObject(dib);
        DeleteDC(mem);
        ReleaseDC(IntPtr.Zero, screen);
        return ok;
    }

    private const uint PW_RENDERFULLCONTENT = 2;

    [StructLayout(LayoutKind.Sequential)]
    private struct RECT { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    private struct BITMAPINFOHEADER
    {
        public int biSize, biWidth, biHeight;
        public short biPlanes, biBitCount;
        public int biCompression, biSizeImage, biXPelsPerMeter, biYPelsPerMeter, biClrUsed, biClrImportant;
    }

    [LibraryImport("user32.dll", SetLastError = true)] [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool SetThreadDesktop(IntPtr desktop);
    [LibraryImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [LibraryImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool PrintWindow(IntPtr hwnd, IntPtr dc, uint flags);
    private delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);
    [DllImport("user32.dll")] private static extern bool EnumChildWindows(IntPtr parent, EnumProc fn, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassNameW(IntPtr hwnd, char[] text, int max);
    [LibraryImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool IsWindowVisible(IntPtr hwnd);
    [LibraryImport("user32.dll")] private static partial IntPtr GetDC(IntPtr hwnd);
    [LibraryImport("user32.dll")] private static partial int ReleaseDC(IntPtr hwnd, IntPtr dc);
    [LibraryImport("gdi32.dll")] private static partial IntPtr CreateCompatibleDC(IntPtr dc);
    [LibraryImport("gdi32.dll")] private static partial IntPtr CreateDIBSection(IntPtr dc, ref BITMAPINFOHEADER bmi, uint usage, out IntPtr bits, IntPtr section, uint offset);
    [LibraryImport("gdi32.dll")] private static partial IntPtr SelectObject(IntPtr dc, IntPtr obj);
    [LibraryImport("gdi32.dll")] [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool DeleteObject(IntPtr obj);
    [LibraryImport("gdi32.dll")] [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool DeleteDC(IntPtr dc);
}
