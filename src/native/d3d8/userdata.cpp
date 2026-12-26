// Saved games and settings per profile.
//
// nhl2004.exe asks SHGetSpecialFolderPathA for "My Documents" and keeps everything the player makes
// in "<Documents>\NHL 2004" (DB, USER, EASO). Each Steel Blades profile gets its own folder instead,
// outside the rebuildable profile copy:
//   <workspace>\saves\<profile>          derived from the game folder <workspace>\profiles\<profile>\game
//   STEELBLADES_DOCUMENTS=<folder>        overrides it (test runs use a separate folder)
// The player's own Documents folder is never touched.
#include "d3d8impl.h"
#include <shlobj.h>
#include <intrin.h>

namespace {
decltype(&SHGetSpecialFolderPathA) g_getSpecialFolderPath;
char g_documents[MAX_PATH];

bool CreateFolders(const char* path)
{
    char partial[MAX_PATH];
    for (size_t i = 0; path[i]; i++)
    {
        partial[i] = path[i];
        partial[i + 1] = 0;
        if ((path[i] == '\\' || path[i] == '/') && i > 2) CreateDirectoryA(partial, nullptr);
    }
    return CreateDirectoryA(path, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

BOOL WINAPI HookSHGetSpecialFolderPathA(HWND owner, LPSTR path, int csidl, BOOL create)
{
    int folder = csidl & ~CSIDL_FLAG_MASK;
    if (path && (folder == CSIDL_PERSONAL || folder == CSIDL_COMMON_DOCUMENTS) && g_documents[0])
    {
        CreateFolders(g_documents);  // the game expects the folder to exist
        strcpy_s(path, MAX_PATH, g_documents);
        static int logged;
        if (logged++ < 3) Log("userdata: documents folder 0x%x -> %s", csidl, g_documents);
        return TRUE;
    }
    BOOL ok = g_getSpecialFolderPath(owner, path, csidl, create);
    Log("userdata: SHGetSpecialFolderPathA 0x%x -> %s", csidl, ok && path ? path : "(failed)");
    return ok;
}

// USER\USER.LOG holds only the controller assignments, one record per slot ("Keyboard", "Joypad 1" ...),
// not per device. When the bridged devices change (buttons, order, names), records saved for the old
// layout would stay in force. The bridge's layout is noted next to the file; a file from another layout
// is moved aside and the game creates fresh defaults. Those defaults are themselves incomplete for
// joysticks (no Pass/Shoot/Pause button): frontend.cpp's FrontendRepairPadConfig fills them in.
// Assignments made with the current layout are kept.
constexpr int kPadLayout = 3;  // raise when the bridged devices change (buttons, order, names)

void ResetStaleControllerSettings()
{
    char ini[MAX_PATH];
    DWORD n = GetModuleFileNameA(GetModuleHandleA("d3d8.dll"), ini, MAX_PATH);
    while (n > 0 && ini[n - 1] != '\\') n--;
    ini[n] = 0;
    strcat_s(ini, "steelblades.ini");
    char testPad[8] = {};
    bool bridge = GetEnvironmentVariableA("STEELBLADES_TESTPAD", testPad, sizeof testPad) ||
                  GetPrivateProfileIntA("input", "xinput", 1, ini);
    char expected[64];
    sprintf_s(expected, "pad-layout %d bridge %d", kPadLayout, bridge ? 1 : 0);

    char folder[MAX_PATH], file[MAX_PATH], marker[MAX_PATH];
    sprintf_s(folder, "%s\\NHL 2004\\USER", g_documents);
    sprintf_s(file, "%s\\USER.LOG", folder);
    sprintf_s(marker, "%s\\steelblades-input.txt", folder);
    char noted[64] = {};
    FILE* f = nullptr;
    if (fopen_s(&f, marker, "rt") == 0 && f)
    {
        if (!fgets(noted, sizeof noted, f)) noted[0] = 0;
        fclose(f);
        for (size_t i = strlen(noted); i > 0 && (noted[i - 1] == '\n' || noted[i - 1] == '\r'); i--) noted[i - 1] = 0;
    }
    if (strcmp(noted, expected) == 0) return;
    if (GetFileAttributesA(file) != INVALID_FILE_ATTRIBUTES)
    {
        SYSTEMTIME t;
        GetLocalTime(&t);
        char aside[MAX_PATH];
        sprintf_s(aside, "%s\\USER.LOG.%04u%02u%02u-%02u%02u%02u.old", folder, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        bool moved = MoveFileA(file, aside) != 0;
        Log("userdata: controller settings from %s, now %s: %s", noted[0] ? noted : "an older version", expected,
            moved ? "moved aside, the game sets up its defaults" : "could not be moved");
        if (!moved) return;
    }
    CreateFolders(folder);
    if (fopen_s(&f, marker, "wt") == 0 && f)
    {
        fprintf(f, "%s\n", expected);
        fclose(f);
    }
}
}  // namespace

void InstallUserData()
{
    if (!GetEnvironmentVariableA("STEELBLADES_DOCUMENTS", g_documents, MAX_PATH))
    {
        // <workspace>\profiles\<profile>\game\nhl2004.exe -> <workspace>\saves\<profile>
        char exe[MAX_PATH];
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        char* parts[4] = {};
        for (int i = 0; i < 4; i++)
        {
            parts[i] = strrchr(exe, '\\');
            if (!parts[i]) break;
            *parts[i] = 0;  // exe: game dir, then profile dir, then profiles, then workspace
        }
        const char* profile = parts[2] ? parts[2] + 1 : nullptr;
        if (parts[3] && profile && _stricmp(parts[3] + 1, "profiles") == 0)
            sprintf_s(g_documents, "%s\\saves\\%s", exe, profile);
        else
            g_documents[0] = 0;  // not started from a Steel Blades workspace: the game keeps its behaviour
    }
    void* original = nullptr;
    if (PatchGameImport("SHELL32.dll", "SHGetSpecialFolderPathA", reinterpret_cast<void*>(&HookSHGetSpecialFolderPathA), &original))
        g_getSpecialFolderPath = reinterpret_cast<decltype(&SHGetSpecialFolderPathA)>(original);
    Log("userdata: saved games in %s", g_documents[0] ? g_documents : "the original Documents folder");
    if (g_documents[0]) ResetStaleControllerSettings();
}

// Network tests on one PC run two games at once. The game allows one instance (a named mutex; the
// second one brings the first to the front and quits). A test instance started with
// STEELBLADES_INSTANCE=2 uses its own mutex name. Players on two PCs are not affected.
namespace {
decltype(&CreateMutexA) g_createMutexA;

HANDLE WINAPI HookCreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL owner, LPCSTR name)
{
    char renamed[MAX_PATH];
    if (name)
    {
        sprintf_s(renamed, "%s (Steel Blades test instance 2)", name);
        name = renamed;
    }
    return g_createMutexA(sa, owner, name);
}
}  // namespace

void InstallTestInstance()
{
    char instance[8] = {};
    if (!GetEnvironmentVariableA("STEELBLADES_INSTANCE", instance, sizeof instance) || strcmp(instance, "2") != 0) return;
    void* original = nullptr;
    if (PatchGameImport("KERNEL32.dll", "CreateMutexA", reinterpret_cast<void*>(&HookCreateMutexA), &original))
        g_createMutexA = reinterpret_cast<decltype(&CreateMutexA)>(original);
    Log("test: second instance (own mutex name)");
}

// STEELBLADES_PROFILE=11: display mode changes the game asks for.
namespace {
decltype(&ChangeDisplaySettingsA) g_changeDisplaySettingsA;
LONG WINAPI HookChangeDisplaySettingsA(DEVMODEA* dm, DWORD flags)
{
    LONG r = g_changeDisplaySettingsA(dm, flags);
    Log("gdi: ChangeDisplaySettingsA(%lux%lu %lu bpp fields %lx, flags %lx) from %p -> %ld", dm ? dm->dmPelsWidth : 0,
        dm ? dm->dmPelsHeight : 0, dm ? dm->dmBitsPerPel : 0, dm ? dm->dmFields : 0, flags, _ReturnAddress(), r);
    return r;
}
}  // namespace

void InstallGdiTrace()
{
    char v[8] = {};
    if (!GetEnvironmentVariableA("STEELBLADES_PROFILE", v, sizeof v) || atoi(v) != 11) return;
    void* original = nullptr;
    if (PatchGameImport("USER32.dll", "ChangeDisplaySettingsA", reinterpret_cast<void*>(&HookChangeDisplaySettingsA), &original))
        g_changeDisplaySettingsA = reinterpret_cast<decltype(&ChangeDisplaySettingsA)>(original);
}
