// Steel Blades d3d8.dll: test trace of the play-by-play bank (STEELBLADES_TRACE_PBP=1). Logs every read of
// pbp\audpbpe.big with its offset and the tick count, so a test can tell which name the commentary fetched and
// when (the offsets map to names through the bank index; tools\scripts\audio_capture.py lines them up with the sound).
#include "d3d8impl.h"

namespace
{
decltype(&CreateFileA) g_createFileA;
decltype(&ReadFile) g_readFile;
HANDLE g_bank = INVALID_HANDLE_VALUE;

HANDLE WINAPI PbpCreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    HANDLE h = g_createFileA(name, access, share, sa, disp, flags, tmpl);
    DWORD err = GetLastError();
    size_t n = name ? strlen(name) : 0;
    if (h != INVALID_HANDLE_VALUE && n >= 11 && _stricmp(name + n - 11, "audpbpe.big") == 0)
    {
        g_bank = h;
        Log("pbp: bank opened (%s), handle %p", name, h);
    }
    SetLastError(err);
    return h;
}

BOOL WINAPI PbpReadFile(HANDLE h, LPVOID buffer, DWORD bytes, LPDWORD read, LPOVERLAPPED ov)
{
    if (h == g_bank && h != INVALID_HANDLE_VALUE)
    {
        DWORD at = ov ? ov->Offset : SetFilePointer(h, 0, nullptr, FILE_CURRENT);
        Log("pbp: read %lu bytes at %lu, tick %lu", bytes, at, GetTickCount());
    }
    return g_readFile(h, buffer, bytes, read, ov);
}
}  // namespace

void InstallPbpTrace()
{
    if (!GetEnvironmentVariableA("STEELBLADES_TRACE_PBP", nullptr, 0)) return;
    void* original = nullptr;
    if (PatchGameImport("KERNEL32.dll", "CreateFileA", reinterpret_cast<void*>(&PbpCreateFileA), &original))
        g_createFileA = reinterpret_cast<decltype(&CreateFileA)>(original);
    if (PatchGameImport("KERNEL32.dll", "ReadFile", reinterpret_cast<void*>(&PbpReadFile), &original))
        g_readFile = reinterpret_cast<decltype(&ReadFile)>(original);
    Log("pbp: tracing reads of the play-by-play bank (test)");
}

// STEELBLADES_TRACE_PORTRAITS=1: the game's player pictures of the match. Before a match it looks up
// "Surname_F_nnnn.fsh" per player with the asset check at 0x557200 (archives, then loose files) and shows a
// silhouette for each one it misses; the hook logs every such lookup with its result.
namespace
{
using ExistsFn = int(__cdecl*)(const char*);
ExistsFn g_exists;

int __cdecl ExistsHook(const char* name)
{
    int found = g_exists(name);
    size_t n = name ? strlen(name) : 0;
    if (n > 4 && _stricmp(name + n - 4, ".fsh") == 0 && strchr(name, '_')) Log("portrait: %s %s", name, found ? "found" : "MISSING");
    return found;
}
}  // namespace

void InstallPortraitTrace()
{
    if (!GetEnvironmentVariableA("STEELBLADES_TRACE_PORTRAITS", nullptr, 0)) return;
    // Trampoline: the first 5 bytes (push ecx; mov ecx, [esp+8]) and a jump behind them.
    static const BYTE entry[] = {0x51, 0x8B, 0x4C, 0x24, 0x08};
    auto* tramp = static_cast<BYTE*>(VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    memcpy(tramp, entry, 5);
    tramp[5] = 0xE9;
    *reinterpret_cast<INT32*>(tramp + 6) = static_cast<INT32>(0x557205 - reinterpret_cast<UINT_PTR>(tramp + 10));
    g_exists = reinterpret_cast<ExistsFn>(tramp);
    if (InstallHook(0x557200, entry, sizeof entry, reinterpret_cast<void*>(&ExistsHook), "portrait trace (test)"))
        Log("portrait: tracing the player picture lookups (test)");
}