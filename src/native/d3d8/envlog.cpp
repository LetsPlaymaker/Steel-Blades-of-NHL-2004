// The player's system at the top of the log, so a report says which Windows and which browser parts ran
// the menu (player report 31.12.2026: a script error in the menu that did not happen here).
//
// At start:     launcher version (steelblades.ini [about] launcher), Windows version and build, Windows
//               scaling of the primary monitor, Wine yes/no.
//               Internet Explorer settings in the registry that change how the menu's pages and scripts
//               run (player report 1.1.2026: tried registry hacks): JScriptReplacement and the
//               FEATURE_BROWSER_EMULATION / FEATURE_ENABLE_PERSISTENCE entries for this exe, HKCU and HKLM.
//               Read only; nothing is ever written there.
// At the menu:  the script engines the menu loaded (jscript.dll, jscript9.dll or jscript9legacy.dll,
//               the latter by default since Windows 11 24H2) with its file version, and the page's
//               document mode (5 = quirks, the mode NHL 2004's pages are made for).
#include "d3d8impl.h"
#include <mshtml.h>
#include <string>

const char* IniPath();  // arrow.cpp: steelblades.ini next to this DLL

namespace
{
std::string g_engines;  // the engines last logged

std::string FileVersion(HMODULE module)
{
    char path[MAX_PATH];
    if (!GetModuleFileNameA(module, path, MAX_PATH)) return "?";
    using SizeFn = DWORD(WINAPI*)(LPCSTR, LPDWORD);
    using InfoFn = BOOL(WINAPI*)(LPCSTR, DWORD, DWORD, LPVOID);
    using QueryFn = BOOL(WINAPI*)(LPCVOID, LPCSTR, LPVOID*, PUINT);
    HMODULE v = LoadLibraryA("version.dll");
    if (!v) return "?";
    auto size = reinterpret_cast<SizeFn>(GetProcAddress(v, "GetFileVersionInfoSizeA"));
    auto info = reinterpret_cast<InfoFn>(GetProcAddress(v, "GetFileVersionInfoA"));
    auto query = reinterpret_cast<QueryFn>(GetProcAddress(v, "VerQueryValueA"));
    std::string text = "?";
    DWORD n = size && info && query ? size(path, nullptr) : 0;
    if (n)
    {
        std::string data(n, '\0');
        VS_FIXEDFILEINFO* fixed = nullptr;
        UINT len = 0;
        if (info(path, 0, n, data.data()) && query(data.data(), "\\", reinterpret_cast<LPVOID*>(&fixed), &len) && fixed)
        {
            char buf[64];
            sprintf_s(buf, "%u.%u.%u.%u", HIWORD(fixed->dwFileVersionMS), LOWORD(fixed->dwFileVersionMS),
                      HIWORD(fixed->dwFileVersionLS), LOWORD(fixed->dwFileVersionLS));
            text = buf;
        }
    }
    FreeLibrary(v);
    return text;
}

std::string RegText(const char* value)
{
    char buf[128] = {};
    DWORD size = sizeof buf;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return "";
    return buf;
}

DWORD RegNumber(const char* value)
{
    DWORD v = 0, size = sizeof v;
    RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", value, RRF_RT_REG_DWORD, nullptr, &v, &size);
    return v;
}

// Scaling of the primary monitor in percent (per-monitor DPI; the game is per-monitor DPI aware).
int ScalingPercent()
{
    UINT dpiX = 0, dpiY = 0;
    using MonitorDpiFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (HMODULE shcore = LoadLibraryA("shcore.dll"))
    {
        if (auto get = reinterpret_cast<MonitorDpiFn>(GetProcAddress(shcore, "GetDpiForMonitor")))
            get(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), 0 /* MDT_EFFECTIVE_DPI */, &dpiX, &dpiY);
        FreeLibrary(shcore);
    }
    if (!dpiX)
    {
        HDC dc = GetDC(nullptr);
        dpiX = static_cast<UINT>(GetDeviceCaps(dc, LOGPIXELSX));
        ReleaseDC(nullptr, dc);
    }
    return static_cast<int>(dpiX * 100 / 96);
}
// One registry value as text ("" = not there). Read only.
std::string IeValue(HKEY root, REGSAM view, const std::string& key, const char* value)
{
    HKEY k = nullptr;
    if (RegOpenKeyExA(root, key.c_str(), 0, KEY_QUERY_VALUE | view, &k) != ERROR_SUCCESS) return "";
    BYTE data[128] = {};
    DWORD type = 0, size = sizeof data - 1;
    LONG r = RegQueryValueExA(k, value, nullptr, &type, data, &size);
    RegCloseKey(k);
    if (r == ERROR_FILE_NOT_FOUND) return "";
    char buf[176];
    if (r != ERROR_SUCCESS) sprintf_s(buf, "unreadable (error %ld)", r);
    else if (type == REG_DWORD && size == 4) sprintf_s(buf, "%lu", *reinterpret_cast<DWORD*>(data));
    else if (type == REG_SZ || type == REG_EXPAND_SZ) sprintf_s(buf, "'%s' (text, not a number)", reinterpret_cast<char*>(data));
    else sprintf_s(buf, "type %lu, %lu bytes", type, size);
    return buf;
}

// A value in HKCU and HKLM: the plain key and the policy key, and for HKLM both registry views (the
// game is a 32-bit program and gets the 32-bit view; a value put only into the 64-bit view has no effect).
std::string IeSetting(const char* label, const char* subKey, const char* value)
{
    struct Place { HKEY root; REGSAM view; const char* base; const char* note; };
    static const Place places[] = {
        {HKEY_CURRENT_USER, 0, "Software\\Microsoft\\Internet Explorer\\Main", ""},
        {HKEY_CURRENT_USER, 0, "Software\\Policies\\Microsoft\\Internet Explorer\\Main", " (policy)"},
        {HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, "Software\\Microsoft\\Internet Explorer\\Main", " (32-bit view)"},
        {HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, "Software\\Policies\\Microsoft\\Internet Explorer\\Main", " (policy, 32-bit view)"},
        {HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, "Software\\Microsoft\\Internet Explorer\\Main", " (64-bit view)"},
        {HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, "Software\\Policies\\Microsoft\\Internet Explorer\\Main", " (policy, 64-bit view)"},
    };
    std::string text = label;
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
    {
        std::string found;
        for (const Place& p : places)
        {
            if (p.root != root) continue;
            std::string v = IeValue(p.root, p.view, std::string(p.base) + subKey, value);
            if (!v.empty()) found += (found.empty() ? "" : ", ") + v + p.note;
        }
        text += std::string(root == HKEY_CURRENT_USER ? ": HKCU " : "; HKLM ") + (found.empty() ? "not set" : found);
    }
    return text;
}

void LogIeRegistry()
{
    char path[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    const char* exe = strrchr(path, '\\');
    exe = exe ? exe + 1 : path;
    Log("ie registry: %s", IeSetting("JScriptReplacement", "", "JScriptReplacement").c_str());
    for (const char* feature : {"FEATURE_BROWSER_EMULATION", "FEATURE_ENABLE_PERSISTENCE"})
        for (const char* name : {exe, "*"})
            Log("ie registry: %s", IeSetting((std::string(feature) + " for " + name).c_str(),
                                             (std::string("\\FeatureControl\\") + feature).c_str(), name).c_str());
}
}  // namespace

void LogEnvironment()
{
    char launcher[64] = {};
    GetPrivateProfileStringA("about", "launcher", "", launcher, sizeof launcher, IniPath());

    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW os = {sizeof os};
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (auto get = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"))) get(&os);
    // Windows 11 reports itself as 10.0; build 22000 and later is Windows 11.
    const char* name = os.dwMajorVersion == 10 ? (os.dwBuildNumber >= 22000 ? "Windows 11" : "Windows 10") : "Windows";
    std::string display = RegText("DisplayVersion");
    if (display.empty()) display = RegText("ReleaseId");

    using WineVersionFn = const char*(CDECL*)();
    auto wine = reinterpret_cast<WineVersionFn>(GetProcAddress(ntdll, "wine_get_version"));

    Log("system: launcher %s, %s %s (build %lu.%lu), scaling %d %%, wine %s", launcher[0] ? launcher : "unknown", name,
        display.empty() ? "-" : display.c_str(), os.dwBuildNumber, RegNumber("UBR"), ScalingPercent(), wine ? wine() : "no");
    LogIeRegistry();
}

// When the menu shows a page and the set of loaded script engines has changed (first page with scripts,
// or an engine loaded later): the engines and the page's document mode.
void LogMenuEngine(IHTMLDocument2* doc)
{
    if (!doc) return;
    std::string engines;
    for (const char* dll : {"jscript.dll", "jscript9.dll", "jscript9legacy.dll"})
        if (HMODULE m = GetModuleHandleA(dll))
            engines += (engines.empty() ? "" : ", ") + std::string(dll) + " " + FileVersion(m);
    if (engines.empty() || engines == g_engines) return;  // no script yet, or nothing new
    g_engines = engines;
    long mode = 0;
    IHTMLDocument6* doc6 = nullptr;
    if (SUCCEEDED(doc->QueryInterface(IID_IHTMLDocument6, reinterpret_cast<void**>(&doc6))) && doc6)
    {
        VARIANT v;
        VariantInit(&v);
        if (SUCCEEDED(doc6->get_documentMode(&v)) && SUCCEEDED(VariantChangeType(&v, &v, 0, VT_I4))) mode = v.lVal;
        VariantClear(&v);
        doc6->Release();
    }
    // The mshtml.dll this process has loaded (version of that file, and where it was loaded from).
    HMODULE mshtml = GetModuleHandleA("mshtml.dll");
    char mshtmlPath[MAX_PATH] = "-";
    if (mshtml) GetModuleFileNameA(mshtml, mshtmlPath, MAX_PATH);
    Log("menu: script engine %s, mshtml %s (%s), document mode %ld", engines.c_str(), mshtml ? FileVersion(mshtml).c_str() : "-", mshtmlPath, mode);
}
