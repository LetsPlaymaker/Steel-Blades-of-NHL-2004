// Steel Blades d3d8.dll: the game's time sources.
//
// nhl2004.exe 1.04 reads the CPU clock from the registry (HKLM\HARDWARE\DESCRIPTION\System\
// CentralProcessor\0 "~MHz", function 0x652580) and only measures it (0x6526D0, 5 x 200 ms of rdtsc
// against QueryPerformanceCounter) when the value is missing. The log gets both the registry value and
// the measured TSC rate, so a player's log shows a mismatch.
//
// STEELBLADES_TIMEWARP (tests only): runs one time source at double speed, to find out which one
// drives the game: tgt (timeGetTime), gtc (GetTickCount), qpc (QueryPerformanceCounter), tsc (the
// game's CPU clock, reported at half its value).
#include "d3d8impl.h"
#include <intrin.h>
#pragma comment(lib, "advapi32.lib")

namespace
{
using DwordFn = DWORD(WINAPI*)();
using QpcFn = BOOL(WINAPI*)(LARGE_INTEGER*);
DwordFn g_timeGetTime, g_getTickCount;
QpcFn g_qpc;
DWORD g_tgtBase, g_gtcBase;
LONGLONG g_qpcBase;
DWORD g_reportedMhz;

DWORD WINAPI WarpTimeGetTime()
{
    DWORD t = g_timeGetTime();
    return g_tgtBase + 2 * (t - g_tgtBase);
}
DWORD WINAPI WarpGetTickCount()
{
    DWORD t = g_getTickCount();
    return g_gtcBase + 2 * (t - g_gtcBase);
}
BOOL WINAPI WarpQpc(LARGE_INTEGER* c)
{
    BOOL ok = g_qpc(c);
    if (ok) c->QuadPart = g_qpcBase + 2 * (c->QuadPart - g_qpcBase);
    return ok;
}

// Replacement of 0x652580: the CPU clock in MHz.
DWORD __cdecl ReportedMhz() { return g_reportedMhz; }

DWORD RegistryMhz()
{
    DWORD mhz = 0, size = sizeof mhz;
    HKEY key;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &key) == ERROR_SUCCESS)
    {
        RegQueryValueExA(key, "~MHz", nullptr, nullptr, reinterpret_cast<BYTE*>(&mhz), &size);
        RegCloseKey(key);
    }
    return mhz;
}

// TSC ticks per second, measured over `ms` against QueryPerformanceCounter.
double MeasureTscMhz(int ms)
{
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    unsigned __int64 t0 = __rdtsc();
    do QueryPerformanceCounter(&b);
    while (b.QuadPart - a.QuadPart < f.QuadPart * ms / 1000);
    unsigned __int64 t1 = __rdtsc();
    return (t1 - t0) * static_cast<double>(f.QuadPart) / (b.QuadPart - a.QuadPart) / 1e6;
}
}  // namespace

void InstallTiming()
{
    DWORD reg = RegistryMhz();
    double tsc = MeasureTscMhz(30);
    Log("timing: CPU clock in the registry (~MHz) %lu, measured TSC %.0f MHz (%+.1f %%)", reg, tsc, reg ? (tsc / reg - 1) * 100 : 0.0);

    char warp[8] = {};
    if (!GetEnvironmentVariableA("STEELBLADES_TIMEWARP", warp, sizeof warp)) return;
    if (!strcmp(warp, "tgt"))
    {
        PatchGameImport("WINMM.dll", "timeGetTime", reinterpret_cast<void*>(&WarpTimeGetTime), reinterpret_cast<void**>(&g_timeGetTime));
        if (g_timeGetTime) g_tgtBase = g_timeGetTime();
    }
    else if (!strcmp(warp, "gtc"))
    {
        PatchGameImport("KERNEL32.dll", "GetTickCount", reinterpret_cast<void*>(&WarpGetTickCount), reinterpret_cast<void**>(&g_getTickCount));
        if (g_getTickCount) g_gtcBase = g_getTickCount();
    }
    else if (!strcmp(warp, "qpc"))
    {
        PatchGameImport("KERNEL32.dll", "QueryPerformanceCounter", reinterpret_cast<void*>(&WarpQpc), reinterpret_cast<void**>(&g_qpc));
        if (g_qpc)
        {
            LARGE_INTEGER c;
            g_qpc(&c);
            g_qpcBase = c.QuadPart;
        }
    }
    else if (!strcmp(warp, "tsc"))
    {
        g_reportedMhz = static_cast<DWORD>(tsc / 2 + 0.5);
        static const BYTE entry[] = {0x83, 0xEC, 0x10, 0x8D, 0x44, 0x24, 0x04, 0x50};
        InstallHook(0x652580, entry, sizeof entry, reinterpret_cast<void*>(&ReportedMhz), "CPU clock (timewarp)");
    }
    Log("timing: TIMEWARP %s (double speed)", warp);
}
