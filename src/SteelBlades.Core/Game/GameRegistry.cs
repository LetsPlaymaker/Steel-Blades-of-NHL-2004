using Microsoft.Win32;

namespace SteelBlades.Core.Game;

/// <summary>
/// Registry values NHL 2004 reads at startup (found by disassembling nhl2004.exe 1.04,
/// functions at 0x407B60 and 0x407360):
/// <list type="bullet">
/// <item>SOFTWARE\EA SPORTS\NHL 2004: "Install Dir" (string, falls back to the current
/// directory), "Installed From" (string, falls back to Install Dir), "Language" (string,
/// "English" maps to Language ID 0), "Version" (DWORD, expected 4).</item>
/// <item>SOFTWARE\Electronic Arts\EA Sports\NHL 2004\ergc: default value, the serial
/// (only used by the online services).</item>
/// </list>
/// The game is a 32-bit program without a manifest. Without admin rights Windows
/// virtualizes its HKLM access into the user's VirtualStore, so the launcher writes there
/// and needs no elevation. The game also writes settings back to the same key.
/// </summary>
public static class GameRegistry
{
    public const string GameKey = @"SOFTWARE\EA SPORTS\NHL 2004";
    public const string SerialKey = @"SOFTWARE\Electronic Arts\EA Sports\NHL 2004\ergc";

    /// <summary>Where the 32-bit game sees HKLM\SOFTWARE when it is not elevated.</summary>
    private const string VirtualStore = @"Software\Classes\VirtualStore\MACHINE\SOFTWARE\WOW6432Node";

    public static string UserGameKeyPath => $@"HKCU\{VirtualStore}\EA SPORTS\NHL 2004";

    public static void Apply(string gameDir, string? serial)
    {
        var dir = Path.GetFullPath(gameDir).TrimEnd('\\') + "\\";
        using (var k = Registry.CurrentUser.CreateSubKey($@"{VirtualStore}\EA SPORTS\NHL 2004"))
        {
            k.SetValue("Install Dir", dir, RegistryValueKind.String);
            k.SetValue("Installed From", dir, RegistryValueKind.String);
            k.SetValue("Language", "English", RegistryValueKind.String);
            k.SetValue("Version", 4, RegistryValueKind.DWord);
        }
        if (!string.IsNullOrWhiteSpace(serial))
        {
            using var k = Registry.CurrentUser.CreateSubKey($@"{VirtualStore}\Electronic Arts\EA Sports\NHL 2004\ergc");
            k.SetValue("", NormalizeSerial(serial), RegistryValueKind.String);
        }
    }

    /// <summary>
    /// The first front-end page (value "TitleUrl" in HKCU\SOFTWARE\EA SPORTS\NHL 2004, read at
    /// 0x407CC1 together with "MainUrl" and "ReturnUrl"; relative to fe\, default
    /// nhl\html\intro.html). With <paramref name="skipIntros"/> EA's short start page, which goes on
    /// to the main menu as soon as it is loaded; otherwise the original intro movie.
    /// </summary>
    public static void SetStartPage(bool skipIntros)
    {
        // Unlike Install Dir and Version, the game reads (0x40A460) and writes these values in
        // HKEY_CURRENT_USER itself.
        using var k = Registry.CurrentUser.CreateSubKey(GameKey);
        k.SetValue("TitleUrl", skipIntros ? @"nhl\html\quick_intro.html" : @"nhl\html\intro.html", RegistryValueKind.String);
        // Another NHL 2004 installation or mod (NHL 2004 Rebuilt) may have put its own pages here; once it
        // is uninstalled the game hangs on a hidden browser error with a black menu (player report 28.12.2026).
        // d3d8.dll checks them too (registry.cpp).
        k.SetValue("MainUrl", @"common\html\main_menu.html", RegistryValueKind.String);
        k.SetValue("ReturnUrl", @"nhl\html\return.html", RegistryValueKind.String);
    }

    /// <summary>Uppercase, without separators. The exact format the game expects is unverified.</summary>
    public static string NormalizeSerial(string serial) =>
        new(serial.Where(char.IsLetterOrDigit).Select(char.ToUpperInvariant).ToArray());

    public static IReadOnlyDictionary<string, object?> ReadCurrent()
    {
        using var k = Registry.CurrentUser.OpenSubKey($@"{VirtualStore}\EA SPORTS\NHL 2004");
        if (k is null) return new Dictionary<string, object?>();
        return k.GetValueNames().ToDictionary(n => n, n => k.GetValue(n));
    }
}
