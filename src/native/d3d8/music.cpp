// Steel Blades d3d8.dll: the EA Trax jukebox plays the soundtrack picked in the launcher.
//
// The jukebox list (built by 0x42ADB0) holds at most 20 songs of 0x10C bytes from object+8:
// char path[0x104], int id (+0x104, NHL 2004's own songs 0xFE..0x107), bool imported (+0x108: play
// the file at path). The count goes to object+0x14F8 at 0x42AFDF. First NHL 2004's ten songs (each
// can be off), then the player's own from Documents\NHL 2004\USER\menu tunes.
//
// MusicList sits at 0x42AFDF: with steelblades\music\music.txt next to the DLL (the launcher writes it
// with the songs from NHL 2005/06/07) it drops NHL 2004's own songs when the soundtrack does not
// include them (original=0) and adds the songs of that folder. Only 20 fit: the player's own songs stay,
// the rest is drawn at random from the soundtrack each time the list is built. The menu shows titles via
// NHLGlobalEvents.js (the launcher adds a table: file name → title, artist, album).
#include "d3d8impl.h"
#include <algorithm>
#include <random>
#include <string>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace
{
constexpr int kMaxSongs = 20;
constexpr int kEntry = 0x10C;

std::string g_dir;           // ...\steelblades\music\ (empty: no imported soundtrack)
bool g_original = true;      // keep NHL 2004's own songs
std::vector<std::string> g_songs;

void Load()
{
    char path[MAX_PATH] = {};
    DWORD n = GetModuleFileNameA(reinterpret_cast<HMODULE>(&__ImageBase), path, MAX_PATH);
    while (n > 0 && path[n - 1] != '\\') n--;
    path[n] = 0;
    std::string dir = std::string(path) + "steelblades\\music\\";
    // music.txt: "original=0|1" (the launcher writes it with the songs)
    HANDLE f = CreateFileA((dir + "music.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    char buf[64] = {};
    DWORD got = 0;
    ReadFile(f, buf, sizeof buf - 1, &got, nullptr);
    CloseHandle(f);
    const char* p = strstr(buf, "original=");
    g_original = !p || p[9] != '0';
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "*.asf").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && strlen(fd.cFileName) + dir.size() < 0x100)
            g_songs.push_back(dir + fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    g_dir = dir;
}

int __cdecl MusicList(BYTE* jukebox, int count)
{
    if (g_songs.empty() || count < 0 || count > kMaxSongs) return count;
    BYTE* list = jukebox + 8;
    // The player's own songs (USER\menu tunes) always stay; NHL 2004's own (if the soundtrack has
    // them) and the imported ones share the other places at random.
    std::vector<std::vector<BYTE>> own, pool;
    for (int i = 0; i < count; i++)
    {
        BYTE* e = list + i * kEntry;
        if (e[0x108]) own.emplace_back(e, e + kEntry);
        else if (g_original) pool.emplace_back(e, e + kEntry);
    }
    for (const auto& song : g_songs)
    {
        std::vector<BYTE> e(kEntry, 0);
        strcpy_s(reinterpret_cast<char*>(e.data()), 0x104, song.c_str());
        e[0x108] = 1;
        pool.push_back(std::move(e));
    }
    std::mt19937 rng(GetTickCount());
    std::shuffle(pool.begin(), pool.end(), rng);
    int kept = 0;
    for (const auto& e : own)
        if (kept < kMaxSongs) memcpy(list + kEntry * kept++, e.data(), kEntry);
    for (const auto& e : pool)
        if (kept < kMaxSongs) memcpy(list + kEntry * kept++, e.data(), kEntry);
    static int logged;
    if (logged++ < 3)
        Log("music: jukebox %d songs (%zu own, pool of %zu: %zu imported%s, from %s)", kept, own.size(), pool.size(), g_songs.size(),
            g_original ? " and NHL 2004's" : "", g_dir.c_str());
    return kept;
}

__declspec(naked) void MusicListHook()
{
    __asm {
        push esi                    // songs the game listed
        push edi                    // the jukebox
        call MusicList
        add esp, 8
        mov dword ptr [edi + 0x14F8], eax
        mov eax, 0x42AFE5           // pop edi / pop esi / pop ebx / add esp, 0x64c / ret
        jmp eax
    }
}
// 0x42B9D0 keeps the song info for the chyron (GetSongArtist/Title/Album) only as pointers. For a
// song of the player's own (menu tunes, and the imported soundtracks) the artist is the file name in a
// stack buffer of the caller: the menu, which reads it again when a page opens, then shows no artist
// (or garbage). SongInfoHook copies the three strings into buffers of its own first.
char g_info[3][256];
DWORD g_songInfoBack = 0x42B9D8;

void __cdecl KeepSongInfo(const char** args)
{
    for (int i = 0; i < 3; i++)
    {
        if (!args[i] || args[i] == g_info[i]) continue;
        strncpy_s(g_info[i], args[i], _TRUNCATE);
        args[i] = g_info[i];
    }
}

__declspec(naked) void SongInfoHook()
{
    __asm {
        push ecx
        lea eax, [esp + 8]          // the three arguments
        push eax
        call KeepSongInfo
        add esp, 4
        pop ecx
        mov eax, dword ptr [esp + 4]    // the replaced instructions
        mov edx, dword ptr [esp + 0xC]
        jmp dword ptr [g_songInfoBack]
    }
}
}  // namespace

void MusicInstall()
{
    static const BYTE info[] = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x54, 0x24, 0x0C};
    InstallHook(0x42B9D0, info, sizeof info, reinterpret_cast<void*>(&SongInfoHook), "song info kept (artist of own songs)");
    Load();
    if (g_songs.empty()) return;
    static const BYTE entry[] = {0x89, 0xB7, 0xF8, 0x14, 0x00, 0x00};  // mov [edi+0x14F8], esi
    InstallHook(0x42AFDF, entry, sizeof entry, reinterpret_cast<void*>(&MusicListHook), "jukebox soundtrack");
}
