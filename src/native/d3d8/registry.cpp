// Steel Blades d3d8.dll: the game's own folder and start pages, whatever else is in the registry.
//
// NHL 2004 builds every menu URL from "Install Dir" (HKLM\SOFTWARE\EA SPORTS\NHL 2004, 0x407DE8) plus
// fe\ plus "MainUrl"/"TitleUrl"/"ReturnUrl" (HKCU, 0x407D16). The launcher writes Install Dir into the
// user's VirtualStore, but another NHL 2004 installation or mod on the same PC (player report 28.12.2026:
// NHL 2004 Rebuilt) can win over it: a real HKLM key the user may write is not virtualized, and mods put
// their own start pages into HKCU. The game then shows that installation's menus, and once it is
// uninstalled a black menu that never responds. So the game is answered here: Install Dir and Installed
// From are always this profile's folder, and a start page that is not a page of this profile goes back to
// EA's default.
#include "d3d8impl.h"
#include <cstdio>
#include <cstring>

bool PatchGameImport(const char* dll, const char* function, void* replacement, void** original);

namespace
{
char g_gameDir[MAX_PATH];  // with a trailing backslash
decltype(&RegQueryValueExA) g_regQueryValueExA;

LONG Answer(const char* value, LPDWORD type, LPBYTE data, LPDWORD size)
{
    DWORD need = static_cast<DWORD>(strlen(value) + 1);
    if (type) *type = REG_SZ;
    if (!size) return data ? ERROR_INVALID_PARAMETER : ERROR_SUCCESS;
    if (!data)
    {
        *size = need;
        return ERROR_SUCCESS;
    }
    if (*size < need)
    {
        *size = need;
        return ERROR_MORE_DATA;
    }
    memcpy(data, value, need);
    *size = need;
    return ERROR_SUCCESS;
}

const char* DefaultPage(const char* name)
{
    if (_stricmp(name, "MainUrl") == 0) return "common\\html\\main_menu.html";
    if (_stricmp(name, "TitleUrl") == 0) return "nhl\\html\\intro.html";
    if (_stricmp(name, "ReturnUrl") == 0) return "nhl\\html\\return.html";
    return nullptr;
}

// A page of this profile: relative, inside fe\, and there.
bool OwnPage(const char* page)
{
    if (!*page || strchr(page, ':') || strstr(page, "..") || page[0] == '\\' || page[0] == '/') return false;
    char path[MAX_PATH * 2];
    sprintf_s(path, "%sfe\\%s", g_gameDir, page);
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

LONG WINAPI HookRegQueryValueExA(HKEY key, LPCSTR name, LPDWORD reserved, LPDWORD type, LPBYTE data, LPDWORD size)
{
    if (name && (_stricmp(name, "Install Dir") == 0 || _stricmp(name, "Installed From") == 0))
    {
        // what the registry says, only for the log
        char seen[MAX_PATH] = {};
        DWORD n = sizeof seen - 1;
        if (g_regQueryValueExA(key, name, reserved, nullptr, reinterpret_cast<LPBYTE>(seen), &n) == ERROR_SUCCESS && _stricmp(seen, g_gameDir) != 0)
            Log("registry: %s was '%s', the game gets '%s'", name, seen, g_gameDir);
        return Answer(g_gameDir, type, data, size);
    }
    const char* fallback = name ? DefaultPage(name) : nullptr;
    if (!fallback) return g_regQueryValueExA(key, name, reserved, type, data, size);
    char page[512] = {};
    DWORD n = sizeof page - 1, t = 0;
    LONG r = g_regQueryValueExA(key, name, reserved, &t, reinterpret_cast<LPBYTE>(page), &n);
    if (r == ERROR_SUCCESS && t == REG_SZ && OwnPage(page)) return g_regQueryValueExA(key, name, reserved, type, data, size);
    if (r == ERROR_SUCCESS || r == ERROR_MORE_DATA) Log("registry: %s '%s' is not a page of this game, using '%s'", name, page, fallback);
    return Answer(fallback, type, data, size);
}
}  // namespace

void InstallRegistryGuard(HINSTANCE dll)
{
    DWORD n = GetModuleFileNameA(dll, g_gameDir, MAX_PATH);
    while (n > 0 && g_gameDir[n - 1] != '\\') n--;
    g_gameDir[n] = 0;
    if (PatchGameImport("ADVAPI32.dll", "RegQueryValueExA", reinterpret_cast<void*>(&HookRegQueryValueExA),
                        reinterpret_cast<void**>(&g_regQueryValueExA)))
        Log("registry: game folder and start pages fixed to %s", g_gameDir);
    else
        Log("registry: RegQueryValueExA import not found");
}
