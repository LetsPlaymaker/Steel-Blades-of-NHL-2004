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
#include <string>
#include <vector>

namespace {
decltype(&SHGetSpecialFolderPathA) g_getSpecialFolderPath;
char g_documents[MAX_PATH];
char g_realDocuments[MAX_PATH];  // where the saves really are, when the game gets a short alias

// The game builds some paths in small stack buffers: USER\USER.LOG (0x5585E0, 128 bytes of locals)
// overflows past about 96 characters of Documents folder and crashes (found 28.12.2026 with the test
// package: ...\work\saves\steelblades-test-2005-06, 100 characters). A player who unpacks into a deep
// folder hits the same. Longer folders are therefore handed to the game as a path relative to its
// current folder (the game folder, <workspace>\profiles\<profile>\game: "..\..\..\saves\<name>"),
// worked out at every request, or else as the folder's 8.3 name. Nothing is created outside the
// Steel Blades folder.
constexpr size_t kMaxGamePath = 60;

// `target` relative to the current folder ("..\..\..\saves\x"), or false (other drive, too long).
bool RelativeToCurrent(const char* target, char* out, size_t size)
{
    char cwd[MAX_PATH];
    DWORD n = GetCurrentDirectoryA(MAX_PATH, cwd);
    if (!n || n >= MAX_PATH) return false;
    auto split = [](const char* path, std::vector<std::string>& parts) {
        std::string cur;
        for (const char* c = path;; c++)
        {
            if (*c == '\\' || *c == '/' || !*c)
            {
                if (!cur.empty()) parts.push_back(cur);
                cur.clear();
                if (!*c) break;
            }
            else
                cur += *c;
        }
    };
    std::vector<std::string> from, to;
    split(cwd, from);
    split(target, to);
    if (from.empty() || to.empty() || _stricmp(from[0].c_str(), to[0].c_str()) != 0) return false;  // another drive
    size_t common = 0;
    while (common < from.size() && common < to.size() && _stricmp(from[common].c_str(), to[common].c_str()) == 0) common++;
    std::string rel;
    for (size_t i = common; i < from.size(); i++) rel += rel.empty() ? ".." : "\\..";
    for (size_t i = common; i < to.size(); i++) rel += (rel.empty() ? "" : "\\") + to[i];
    if (rel.empty()) rel = ".";
    if (rel.size() > kMaxGamePath || rel.size() >= size) return false;
    strcpy_s(out, size, rel.c_str());
    return true;
}

// The folder's 8.3 name if short enough, or false.
bool ShortName(const char* real, char* out, size_t size)
{
    char shortName[MAX_PATH];
    DWORD n = GetShortPathNameA(real, shortName, MAX_PATH);
    if (!n || n >= MAX_PATH || strlen(shortName) > kMaxGamePath || strchr(shortName, ' ')) return false;
    strcpy_s(out, size, shortName);
    return true;
}

// Test packages before 28.12.2026 linked long saves folders from %LOCALAPPDATA%\SteelBlades\saves\<hash>
// (junctions). Those links are removed, then the folders if empty; the saved games they pointed to stay
// where they are (removing a junction never touches its target).
void RemoveOldAliases()
{
    wchar_t local[MAX_PATH], dir[MAX_PATH], saves[MAX_PATH], pattern[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return;
    swprintf_s(dir, L"%s\\SteelBlades", local);
    swprintf_s(saves, L"%s\\saves", dir);
    if (GetFileAttributesW(saves) == INVALID_FILE_ATTRIBUTES) return;
    swprintf_s(pattern, L"%s\\*", saves);
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW(pattern, &fd);
    int removed = 0;
    if (find != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            wchar_t link[MAX_PATH];
            swprintf_s(link, L"%s\\%s", saves, fd.cFileName);
            if (RemoveDirectoryW(link)) removed++;  // a junction: only the link goes
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    bool savesGone = RemoveDirectoryW(saves) != 0;  // only if empty
    bool dirGone = savesGone && RemoveDirectoryW(dir) != 0;
    Log("userdata: old saves links in %%LOCALAPPDATA%%\\SteelBlades removed: %d%s", removed,
        dirGone ? ", folder removed" : savesGone ? "" : " (folder kept: not empty)");
}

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
        CreateFolders(g_realDocuments[0] ? g_realDocuments : g_documents);  // the game expects the folder to exist
        char relative[MAX_PATH];
        if (g_realDocuments[0] && RelativeToCurrent(g_realDocuments, relative, sizeof relative))
            strcpy_s(g_documents, relative);  // from the folder the game is in right now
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
// Saved seasons, dynasties and tournaments hold the dates and years of the start year they were made with
// (seasonyear.cpp). DB\steelblades-year.txt notes that year; when it differs from the game's start year
// now (no note: 2003), every saved game in DB except the exhibition settings (*.exh) and Steel Blades'
// own notes is moved aside (<name>.year<old>.old), and the game offers a fresh start.
void SeasonYearSaves()
{
    char folder[MAX_PATH], marker[MAX_PATH];
    sprintf_s(folder, "%s\\NHL 2004\\DB", g_realDocuments[0] ? g_realDocuments : g_documents);
    sprintf_s(marker, "%s\\steelblades-year.txt", folder);
    int noted = 2003;
    FILE* f = nullptr;
    if (fopen_s(&f, marker, "rt") == 0 && f)
    {
        char line[16] = {};
        if (fgets(line, sizeof line, f) && atoi(line) >= 2003) noted = atoi(line);
        fclose(f);
    }
    const int year = SeasonStartYear();
    if (noted == year) return;
    if (GetFileAttributesA(folder) == INVALID_FILE_ATTRIBUTES)
    {
        if (year == 2003) return;
        CreateFolders(folder);
    }
    char pattern[MAX_PATH];
    sprintf_s(pattern, "%s\\*", folder);
    WIN32_FIND_DATAA d;
    HANDLE h = FindFirstFileA(pattern, &d);
    int moved = 0, failed = 0;
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const char* ext = strrchr(d.cFileName, '.');
            if (ext && (_stricmp(ext, ".exh") == 0 || _stricmp(ext, ".old") == 0 || _stricmp(ext, ".sha256") == 0)) continue;
            if (_strnicmp(d.cFileName, "steelblades-", 12) == 0 || strstr(d.cFileName, ".bak-")) continue;
            char from[MAX_PATH], to[MAX_PATH];
            sprintf_s(from, "%s\\%s", folder, d.cFileName);
            sprintf_s(to, "%s\\%s.year%d.old", folder, d.cFileName, noted);
            if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING)) moved++;
            else failed++;
        } while (FindNextFileA(h, &d));
        FindClose(h);
    }
    Log("userdata: saved games were made for a start in %d, the game starts in %d now: %d moved aside%s", noted, year, moved,
        failed ? " (some could not be moved)" : "");
    if (failed) return;
    if (fopen_s(&f, marker, "wt") == 0 && f)
    {
        fprintf(f, "%d\n", year);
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
        // The launcher may name another folder in saves (steelblades-saves.txt next to the game):
        // saved games of one roster season do not fit another (they refer to its players by number).
        char folder[MAX_PATH] = {};
        {
            char file[MAX_PATH];
            strcpy_s(file, exe);
            if (char* slash = strrchr(file, '\\'))
            {
                *(slash + 1) = 0;
                strcat_s(file, "steelblades-saves.txt");
                FILE* f = nullptr;
                if (fopen_s(&f, file, "rt") == 0 && f)
                {
                    if (!fgets(folder, sizeof folder, f)) folder[0] = 0;
                    fclose(f);
                }
                for (char* c = folder; *c; c++)  // one plain folder name only
                    if (*c == '\r' || *c == '\n') { *c = 0; break; }
                if (strpbrk(folder, "\\/:") || strstr(folder, "..")) folder[0] = 0;
            }
        }
        char* parts[4] = {};
        for (int i = 0; i < 4; i++)
        {
            parts[i] = strrchr(exe, '\\');
            if (!parts[i]) break;
            *parts[i] = 0;  // exe: game dir, then profile dir, then profiles, then workspace
        }
        const char* profile = parts[2] ? parts[2] + 1 : nullptr;
        if (parts[3] && profile && _stricmp(parts[3] + 1, "profiles") == 0)
            sprintf_s(g_documents, "%s\\saves\\%s", exe, folder[0] ? folder : profile);
        else
            g_documents[0] = 0;  // not started from a Steel Blades workspace: the game keeps its behaviour
    }
    if (g_documents[0] && strlen(g_documents) > kMaxGamePath)
    {
        CreateFolders(g_documents);
        strcpy_s(g_realDocuments, g_documents);
        char alias[MAX_PATH];
        if (RelativeToCurrent(g_realDocuments, alias, sizeof alias) || ShortName(g_realDocuments, alias, sizeof alias))
        {
            strcpy_s(g_documents, alias);
            Log("userdata: saves folder has %zu characters, the game gets %s", strlen(g_realDocuments), g_documents);
        }
        else
        {
            g_realDocuments[0] = 0;
            Log("userdata: saves folder has %zu characters and no short form: very long paths can crash the game", strlen(g_documents));
        }
    }
    RemoveOldAliases();
    void* original = nullptr;
    if (PatchGameImport("SHELL32.dll", "SHGetSpecialFolderPathA", reinterpret_cast<void*>(&HookSHGetSpecialFolderPathA), &original))
        g_getSpecialFolderPath = reinterpret_cast<decltype(&SHGetSpecialFolderPathA)>(original);
    Log("userdata: saved games in %s", g_realDocuments[0] ? g_realDocuments : g_documents[0] ? g_documents : "the original Documents folder");
    if (g_documents[0]) ResetStaleControllerSettings();
    if (g_documents[0]) SeasonYearSaves();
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
