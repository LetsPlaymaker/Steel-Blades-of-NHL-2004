// The game year follows the roster season (2004/05 rosters: the game starts in October 2004, ...).
//
// NHL 2004 has its first season, 2003/04, built in: the game date [0x797830] starts on 7 October 2003
// (0x6DBF50), a league's year (+0x58) starts at 2003, the season calendar runs from 8 October 2003
// (0x567750) with milestones in 2004 (0x57DB66, 0x585FE1, 0x58675F), a season's number is year - 2003
// (0x498E8D, 0x5795C2, 0x582201 ...), and stored records compare their year with 2003 (before the first
// season = history, e.g. career statistics). Every one of these is the same constant: replacing 2003 by
// the start year Y, 2004 by Y + 1 and the last finished season 2002 by Y - 1 (52 places) keeps them consistent. Later seasons of a dynasty
// count on from the start year as before. The database's own year origin (1959) stays.
//
// The launcher writes the start year next to the game (steelblades-year.txt, from the picked roster
// season); without it nothing changes. STEELBLADES_YEAR=<year> overrides it (tests).
// Saved seasons and dynasties hold dates and years of the year they were started in: a saves folder
// whose games come from another start year gets them moved aside (userdata.cpp, SeasonYearSaves).
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "d3d8impl.h"

namespace
{
int g_year = 2003;

// Addresses of the 32-bit immediates (the instruction bytes before them differ: mov, cmp, sub, push, add).
const DWORD kYear2003[] = {
    0x47F10F, 0x480873, 0x480ABA, 0x480B9C, 0x480D4F, 0x481109, 0x4816E2, 0x48193A, 0x481A1F, 0x482E22,
    0x49087A, 0x498E8F, 0x498F2D, 0x567758, 0x56776F, 0x567BD2, 0x567BE3, 0x568017, 0x56810F, 0x5681B5,
    0x5681D5, 0x56BCA3, 0x56BE5D, 0x56D6B2, 0x56F736, 0x5795C3, 0x57CA0F, 0x57D4CB, 0x58041E, 0x5807E5,
    0x581CFF, 0x581F2F, 0x582203, 0x582304, 0x5823D3, 0x5824D4, 0x5825D7, 0x585C9B, 0x6B7089, 0x6DBF55,
};
const DWORD kYear2004[] = {0x56777D, 0x57DB6B, 0x585FE6, 0x586764};
// The last finished season (2002 = 2002/03): handed to the profile statistics (0x44056C, 0x44059C: only
// seasons up to it are listed), the default without a league (0x44CFED, 0x455316), year - 2002 (0x4676B3).
const DWORD kYear2002[] = {0x43E242, 0x44056D, 0x44059D, 0x44CFEE, 0x455317, 0x4676B4, 0x568133, 0x578891};
}  // namespace

int SeasonStartYear() { return g_year; }

void InstallSeasonYear()
{
    char value[16] = {};
    int year = 0;
    if (GetEnvironmentVariableA("STEELBLADES_YEAR", value, sizeof value)) year = atoi(value);
    if (!year)
    {
        char path[MAX_PATH];
        DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
        while (n > 0 && path[n - 1] != '\\') n--;
        path[n] = 0;
        strcat_s(path, "steelblades-year.txt");
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rt") == 0 && f)
        {
            if (fgets(value, sizeof value, f)) year = atoi(value);
            fclose(f);
        }
    }
    if (year == 0 || year == 2003) return;
    if (year < 2003 || year > 2030)
    {
        Log("season year: %d ignored (2003..2030)", year);
        return;
    }
    // all or nothing: every place must still hold its original value
    for (DWORD a : kYear2003)
        if (*reinterpret_cast<const DWORD*>(a) != 2003)
        {
            Log("season year: 0x%06lX holds %lu, not 2003 - the game stays in 2003", a, *reinterpret_cast<const DWORD*>(a));
            return;
        }
    for (DWORD a : kYear2004)
        if (*reinterpret_cast<const DWORD*>(a) != 2004)
        {
            Log("season year: 0x%06lX holds %lu, not 2004 - the game stays in 2003", a, *reinterpret_cast<const DWORD*>(a));
            return;
        }
    for (DWORD a : kYear2002)
        if (*reinterpret_cast<const DWORD*>(a) != 2002)
        {
            Log("season year: 0x%06lX holds %lu, not 2002 - the game stays in 2003", a, *reinterpret_cast<const DWORD*>(a));
            return;
        }
    auto write = [](DWORD a, DWORD v) {
        DWORD old;
        if (!VirtualProtect(reinterpret_cast<void*>(a), 4, PAGE_EXECUTE_READWRITE, &old)) return false;
        *reinterpret_cast<DWORD*>(a) = v;
        VirtualProtect(reinterpret_cast<void*>(a), 4, old, &old);
        return true;
    };
    int done = 0;
    for (DWORD a : kYear2003) done += write(a, static_cast<DWORD>(year)) ? 1 : 0;
    for (DWORD a : kYear2004) done += write(a, static_cast<DWORD>(year + 1)) ? 1 : 0;
    for (DWORD a : kYear2002) done += write(a, static_cast<DWORD>(year - 1)) ? 1 : 0;
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    g_year = year;
    Log("season year: the game starts in %d/%02d (%d places)", year, (year + 1) % 100, done);
}
