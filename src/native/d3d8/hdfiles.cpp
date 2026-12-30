// Steel Blades d3d8.dll: higher-resolution game files picked in the launcher.
//
// The launcher's import builds replacement files from the player's NHL 06/07 discs into
// steelblades\hd\<group>\<game path> (e.g. steelblades\hd\arena\gamedata\arena.viv). Each group is
// switched in steelblades.ini, [hd] <group>=1. The game opens its files with CreateFileA and a full
// path; a path under the game folder whose replacement exists in an enabled group is opened from
// there instead. Switching needs no profile rebuild: only the ini changes.
#include "d3d8impl.h"
#include <cctype>
#include <string>
#include <unordered_map>

extern "C" IMAGE_DOS_HEADER __ImageBase;
const char* IniPath();

namespace
{
decltype(&CreateFileA) g_createFileA;
std::string g_gameDir;                                   // ...\game\ (upper case)
std::unordered_map<std::string, std::string> g_files;    // upper-case game path → replacement

std::string Upper(std::string s)
{
    for (char& c : s) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    for (char& c : s) if (c == '/') c = '\\';
    return s;
}

void Collect(const std::string& root, const std::string& rel)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((root + rel + "*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        std::string name = fd.cFileName;
        if (name == "." || name == "..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) Collect(root, rel + name + "\\");
        else g_files[Upper(rel + name)] = root + rel + name;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

HANDLE WINAPI HdCreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    if (name && !(access & GENERIC_WRITE))
    {
        std::string path = Upper(name);
        if (path.compare(0, g_gameDir.size(), g_gameDir) == 0)
        {
            auto it = g_files.find(path.substr(g_gameDir.size()));
            if (it != g_files.end())
            {
                HANDLE h = g_createFileA(it->second.c_str(), access, share, sa, disp, flags, tmpl);
                if (h != INVALID_HANDLE_VALUE) return h;
            }
        }
    }
    return g_createFileA(name, access, share, sa, disp, flags, tmpl);
}
}  // namespace

void InstallHdFiles()
{
    char dir[MAX_PATH];
    DWORD len = GetModuleFileNameA(reinterpret_cast<HMODULE>(&__ImageBase), dir, MAX_PATH);
    while (len > 0 && dir[len - 1] != '\\') len--;
    dir[len] = 0;
    std::string game = dir;
    std::string hd = game + "steelblades\\hd\\";
    // the groups present on disk, each switched by its own key
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((hd + "*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::string on;
    do
    {
        std::string group = fd.cFileName;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || group == "." || group == "..") continue;
        if (GetPrivateProfileIntA("hd", group.c_str(), 0, IniPath()) == 0) continue;
        Collect(hd + group + "\\", "");
        on += " " + group;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    if (g_files.empty()) return;
    g_gameDir = Upper(game);
    if (!PatchGameImport("KERNEL32.dll", "CreateFileA", reinterpret_cast<void*>(&HdCreateFileA), reinterpret_cast<void**>(&g_createFileA)))
    {
        Log("hd files: CreateFileA import not found");
        return;
    }
    Log("hd files:%s (%zu files)", on.c_str(), g_files.size());
}
