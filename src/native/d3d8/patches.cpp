// Steel Blades d3d8.dll: code patches for nhl2004.exe (version 1.04).
// Every patch first checks the original bytes, so a different executable is left untouched.
#include "d3d8impl.h"
#include <intrin.h>
#include <cmath>
#include <cstring>
#include <string>

namespace
{
bool HookFunction(DWORD address, const BYTE* expected, size_t expectedLen, void* target, const char* name)
{
    auto* code = reinterpret_cast<BYTE*>(static_cast<UINT_PTR>(address));
    if (memcmp(code, expected, expectedLen) != 0)
    {
        Log("patch %s: unexpected code at %08lx, not applied", name, address);
        return false;
    }
    DWORD old;
    VirtualProtect(code, 5, PAGE_EXECUTE_READWRITE, &old);
    code[0] = 0xE9;  // jmp rel32
    *reinterpret_cast<INT32*>(code + 1) = static_cast<INT32>(reinterpret_cast<BYTE*>(target) - (code + 5));
    VirtualProtect(code, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), code, 5);
    Log("patch %s: applied at %08lx", name, address);
    return true;
}

// Replaces bytes after checking the original ones.
bool PatchBytes(DWORD address, const BYTE* expected, const BYTE* replacement, size_t len, const char* name)
{
    auto* code = reinterpret_cast<BYTE*>(static_cast<UINT_PTR>(address));
    if (memcmp(code, expected, len) != 0)
    {
        Log("patch %s: unexpected code at %08lx, not applied", name, address);
        return false;
    }
    DWORD old;
    VirtualProtect(code, len, PAGE_EXECUTE_READWRITE, &old);
    memcpy(code, replacement, len);
    VirtualProtect(code, len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), code, len);
    return true;
}

// 0x406C10: void GetResolution(int index, int* width, int* height). The original maps the five
// menu entries to 640x480 .. 1600x1200. Steel Blades renders matches at the configured size.
void __cdecl GameResolution(int, int* width, int* height)
{
    UINT w, h;
    DisplayGameResolution(&w, &h);
    *width = static_cast<int>(w);
    *height = static_cast<int>(h);
}
// ---- diagnostics: the game's audio lock (mutex handle at 0x7D5E98, lock 0x658190, unlock
// 0x6581B0). STEELBLADES_PROFILE=3 logs long waits for it and long holds of it.
LARGE_INTEGER g_lockFreq;
thread_local int t_lockDepth;
thread_local LONGLONG t_lockTaken;
thread_local void* t_lockCaller;

double TicksToMs(LONGLONG t) { return t * 1000.0 / g_lockFreq.QuadPart; }

int __cdecl ProfiledLock()
{
    LARGE_INTEGER a, b;
    PerfCount(PerfAudioLock);
    QueryPerformanceCounter(&a);
    WaitForSingleObject(*reinterpret_cast<HANDLE*>(0x7D5E98), INFINITE);
    QueryPerformanceCounter(&b);
    double waited = TicksToMs(b.QuadPart - a.QuadPart);
    if (t_lockDepth++ == 0)
    {
        t_lockTaken = b.QuadPart;
        t_lockCaller = _ReturnAddress();
    }
    if (waited > 10) Log("audio lock: thread %lu waited %.1f ms (caller %p)", GetCurrentThreadId(), waited, _ReturnAddress());
    return 0;
}

int __cdecl ProfiledUnlock()
{
    if (t_lockDepth > 0 && --t_lockDepth == 0)
    {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double held = TicksToMs(now.QuadPart - t_lockTaken);
        if (held > 10) Log("audio lock: thread %lu held %.1f ms (taken by %p)", GetCurrentThreadId(), held, t_lockCaller);
    }
    ReleaseMutex(*reinterpret_cast<HANDLE*>(0x7D5E98));
    return 0;
}
using SleepFn = void(WINAPI*)(DWORD);
SleepFn g_sleep;
void WINAPI ProfiledSleep(DWORD ms)
{
    LARGE_INTEGER a, b;
    QueryPerformanceCounter(&a);
    g_sleep(ms);
    QueryPerformanceCounter(&b);
    double took = TicksToMs(b.QuadPart - a.QuadPart);
    if (took > ms + 15.0)
        Log("sleep: thread %lu Sleep(%lu) took %.1f ms (caller %p)", GetCurrentThreadId(), ms, took, _ReturnAddress());
}
// ---- diagnostics: simulation steps per rendered frame (STEELBLADES_PROFILE=4).
// 0x5589D0 is the game's "is a simulation step due?" test; every true result runs one step.
using TickDueFn = int(__cdecl*)(void*);
TickDueFn g_tickDue;
volatile LONG g_ticksThisFrame;
int __cdecl CountedTickDue(void* arg)
{
    int r = g_tickDue(arg);
    if (r) InterlockedIncrement(&g_ticksThisFrame);
    return r;
}
// 0x61ECC0: EAGL::ViewPort::SetPerspective(float fovDegrees, float aspect, float zNear, float zFar),
// thiscall. The engine treats fov as the horizontal angle and derives the vertical scale as
// cot(fov/2) * aspect; the culling planes come from the same values. For a wider picture (A > 4:3)
// the vertical view stays as designed and the horizontal angle grows (Hor+):
//   cot(fov'/2) = cot(fov/2) * aspect / A,  aspect' = A   =>  same vertical scale, x scale fits A.
void __stdcall AdjustPerspective(float* args, void* viewport)
{
    CameraNoteViewport(viewport);
    double screen = DisplayAspect();
    float aspect = args[1];
    if (screen < 1.34 || aspect < 1.0f || aspect > 1.34f) return;  // only views made for 4:3
    double half = args[0] * 3.14159265358979 / 360.0;
    double widened = atan(tan(half) * screen / aspect);
    args[0] = static_cast<float>(widened * 360.0 / 3.14159265358979);
    args[1] = static_cast<float>(screen);
}

__declspec(naked) void PerspectiveHook()
{
    __asm {
        push ecx                    // this (kept)
        push ecx                    // viewport
        lea eax, [esp + 12]         // first argument
        push eax
        call AdjustPerspective
        pop ecx
        fld dword ptr ds:[0x72D648] // the instruction the jump replaced
        mov eax, 0x61ECC6
        jmp eax
    }
}
// 0x478A60 (called while a season league loads, 0x585BAF) picks two random teams. The first must have
// a non-zero entry in the league's team table (league+0xA0, count at league+0x24); in one case of ten
// (rand() % 10 == 0, kept in edi) the second must have a zero entry, otherwise it is any other team.
// Both picks re-roll until they succeed: with no team of the wanted kind the game hangs for ever at
// 100% CPU (a test season with every entry set loaded into exactly that). The hook at 0x478A85 makes
// the same choice from the teams that qualify, with the game's rand(); if none qualifies it takes any
// other team.
int __cdecl GameRand() { return reinterpret_cast<int(__cdecl*)()>(0x6807DF)(); }

BYTE* LeagueTeams()
{
    BYTE* league = nullptr;
    __asm {
        mov eax, 0x5621F0
        call eax          // global holder
        mov ecx, eax
        mov eax, 0x562240
        call eax          // league (thiscall), may be null
        mov league, eax
    }
    return league;
}

unsigned __int64 __cdecl PickTeams(int kind)
{
    BYTE* league = LeagueTeams();
    int n = league ? *reinterpret_cast<int*>(league + 0x24) : 0;
    if (n < 1 || n > 64) return 0;
    const int* entry = reinterpret_cast<const int*>(league + 0xA0);
    int set[64], zero[64], sets = 0, zeros = 0;
    for (int i = 0; i < n; i++) (entry[i] ? set[sets++] : zero[zeros++]) = i;
    static bool logged;
    int first;
    if (sets) first = set[GameRand() % sets];
    else
    {
        first = GameRand() % n;
        if (!logged) Log("patch random teams: no team of the first kind among %d, took any", n);
        logged = true;
    }
    int second = first;
    if (kind == 0 && zeros)
        second = zero[GameRand() % zeros];
    else if (n > 1)
    {
        if (kind == 0 && !logged)
        {
            Log("patch random teams: no team of the second kind among %d (the original re-rolled for ever), took any", n);
            logged = true;
        }
        second = GameRand() % (n - 1);
        if (second >= first) second++;
    }
    return static_cast<unsigned __int64>(static_cast<unsigned>(second)) << 32 | static_cast<unsigned>(first);
}

__declspec(naked) void RandomTeamsHook()
{
    __asm {
        push edi                    // rand() % 10, 0 = second team of the other kind
        call PickTeams              // eax = first, edx = second
        add esp, 4
        mov ebx, eax
        mov ecx, edx
        mov [esp + 0x18], ebx       // the original keeps both picks in these locals
        mov [esp + 0x14], ecx
        mov eax, 0x478B59           // continues with push ecx / push ebx / call 0x4778A0
        jmp eax
    }
}

// 0x556FE0 int OpenArchivePath(const char* path, int flags): a path without '|' is looked up as
// "|" + path, built in a 128-byte stack buffer without a length check (0x645400 does the lookup). The
// path is already absolute (the game folder plus e.g. "FE/local.viv"), so a game folder of about 115
// characters or more overflows the buffer and the game crashes right after the start (player report
// 31.12.2026: the package unpacked into Documents, game folder of 125 characters). The same work with a
// buffer of any length.
int __cdecl OpenArchivePath(const char* path, int flags)
{
    *reinterpret_cast<const char**>(0x7B3A98) = path;
    if (strchr(path, '|')) return 0;
    std::string piped = std::string("|") + path;
    return reinterpret_cast<int(__cdecl*)(const char*, int)>(0x645400)(piped.c_str(), flags);
}
}  // namespace

// For other parts of the DLL (camera.cpp): a checked jump from `address` to `target`.
bool InstallHook(DWORD address, const BYTE* expected, size_t expectedLen, void* target, const char* name)
{
    return HookFunction(address, expected, expectedLen, target, name);
}

// Called once per Present: returns the simulation steps since the previous Present (-1: not measured).
int TakeSimSteps()
{
    if (!g_tickDue) return -1;
    return static_cast<int>(InterlockedExchange(&g_ticksThisFrame, 0));
}

void InstallGamePatches()
{
    CameraInstall();
    MusicInstall();
    static const BYTE perspectiveEntry[] = {0xD9, 0x05, 0x48, 0xD6, 0x72, 0x00};
    if (DisplayAspect() > 1.34)
        HookFunction(0x61ECC0, perspectiveEntry, sizeof perspectiveEntry, reinterpret_cast<void*>(&PerspectiveHook), "widescreen (Hor+)");
    char profile[8] = {};
    if (GetEnvironmentVariableA("STEELBLADES_PROFILE", profile, sizeof profile) && atoi(profile) == 4)
    {
        // Trampoline: the 5 original bytes (mov eax, [0x7B3D90]) and a jump back behind them.
        static const BYTE tickEntry[] = {0xA1, 0x90, 0x3D, 0x7B, 0x00};
        auto* tramp = static_cast<BYTE*>(VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        memcpy(tramp, tickEntry, 5);
        tramp[5] = 0xE9;
        *reinterpret_cast<INT32*>(tramp + 6) = static_cast<INT32>(0x5589D5 - reinterpret_cast<UINT_PTR>(tramp + 10));
        if (HookFunction(0x5589D0, tickEntry, sizeof tickEntry, reinterpret_cast<void*>(&CountedTickDue), "sim step counter"))
            g_tickDue = reinterpret_cast<TickDueFn>(tramp);
    }
    if (GetEnvironmentVariableA("STEELBLADES_PROFILE", profile, sizeof profile) && atoi(profile) == 3)
    {
        QueryPerformanceFrequency(&g_lockFreq);
        static const BYTE lockEntry[] = {0xA1, 0x98, 0x5E, 0x7D, 0x00, 0x6A, 0xFF};
        static const BYTE unlockEntry[] = {0xA1, 0x98, 0x5E, 0x7D, 0x00, 0x50};
        HookFunction(0x658190, lockEntry, sizeof lockEntry, reinterpret_cast<void*>(&ProfiledLock), "audio lock profile");
        PatchGameImport("KERNEL32.dll", "Sleep", reinterpret_cast<void*>(&ProfiledSleep), reinterpret_cast<void**>(&g_sleep));
        HookFunction(0x6581B0, unlockEntry, sizeof unlockEntry, reinterpret_cast<void*>(&ProfiledUnlock), "audio unlock profile");
    }
    static const BYTE resolutionEntry[] = {0x8B, 0x54, 0x24, 0x04, 0x83, 0xFA, 0x04, 0xB8, 0x80, 0x02, 0x00, 0x00};
    static const BYTE randomTeamsEntry[] = {0xE8, 0x66, 0x97, 0x0E, 0x00};  // call 0x5621F0
    HookFunction(0x478A85, randomTeamsEntry, sizeof randomTeamsEntry, reinterpret_cast<void*>(&RandomTeamsHook), "random teams (no endless re-roll)");
    // 0x42DCD0 names a league type for the front end (types 3..10, flag = online). For Elitserien,
    // SM-liiga and DEL online it asks the string table for 0x127F/0x127E/0x127D, which do not exist (the
    // table ends at 0x127B) and are not range checked: Elitserien and DEL get garbage text, SM-liiga a
    // pointer into unmapped memory and the game crashes when its screen opens. The online variants get
    // 0xB7F "Online National Tournaments", like the offline ones get 0xB7E "National Tournaments".
    {
        static const BYTE andSwe[] = {0x25, 0x01, 0x07, 0x00, 0x00}, andFin[] = {0x25, 0x00, 0x07, 0x00, 0x00},
                          andGer[] = {0x25, 0xFF, 0x06, 0x00, 0x00}, andOne[] = {0x25, 0x01, 0x00, 0x00, 0x00};
        if (PatchBytes(0x42DD28, andSwe, andOne, 5, "league names") && PatchBytes(0x42DD37, andFin, andOne, 5, "league names") &&
            PatchBytes(0x42DD46, andGer, andOne, 5, "league names"))
            Log("patch league names (online Elitserien/SM-liiga/DEL: no missing text): applied");
    }
    {
        // 0x43EED0 FillScoringLeadersGrid picks regular season or playoff statistics by league type
        // (switch index bytes at 0x43F028, targets 0x43F01C: case 0 = playoffs, 1 = regular season,
        // 2 = playoffs only when the league is in its playoff phase). EA gave Season (type 3) case 0:
        // the Season Central scoring leaders showed only zeros all season (every player 0 GP). Season
        // gets case 2 like Dynasty.
        static const BYTE seasonCase[] = {0x00}, phaseCase[] = {0x02};
        if (PatchBytes(0x43F028, seasonCase, phaseCase, 1, "season scoring leaders"))
            Log("patch season scoring leaders (regular season statistics, not playoffs): applied");
    }
    static const BYTE archivePathEntry[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00};
    HookFunction(0x556FE0, archivePathEntry, sizeof archivePathEntry, reinterpret_cast<void*>(&OpenArchivePath), "long game folder");
    HookFunction(0x406C10, resolutionEntry, sizeof resolutionEntry, reinterpret_cast<void*>(&GameResolution), "resolution");
}
