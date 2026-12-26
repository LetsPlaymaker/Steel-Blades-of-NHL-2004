// Crash report: when the game dies from an unhandled exception, the log gets the exception, the
// module and offset where it happened, the registers and the return addresses on the stack.
// nhl2004.exe installs its own filter; it is kept and called after the report.
#include "d3d8impl.h"

namespace {
LPTOP_LEVEL_EXCEPTION_FILTER g_gameFilter;

// "module+offset" for an address in a loaded image, or false.
bool Describe(DWORD address, char* out, size_t size)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(reinterpret_cast<void*>(static_cast<UINT_PTR>(address)), &mbi, sizeof mbi) || mbi.Type != MEM_IMAGE ||
        !(mbi.Protect & 0xF0))
        return false;
    HMODULE module = static_cast<HMODULE>(mbi.AllocationBase);
    char path[MAX_PATH];
    if (!GetModuleFileNameA(module, path, MAX_PATH)) return false;
    const char* name = strrchr(path, '\\');
    sprintf_s(out, size, "%s+%lx", name ? name + 1 : path, address - reinterpret_cast<DWORD>(module));
    return true;
}

void Report(EXCEPTION_POINTERS* info)
{
    {
        const EXCEPTION_RECORD* e = info->ExceptionRecord;
        const CONTEXT* c = info->ContextRecord;
        char where[MAX_PATH + 16] = "?";
        Describe(reinterpret_cast<DWORD>(e->ExceptionAddress), where, sizeof where);
        Log("crash: exception %08lx at %08lx (%s), thread %lu", e->ExceptionCode, reinterpret_cast<DWORD>(e->ExceptionAddress),
            where, GetCurrentThreadId());
        if (e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && e->NumberParameters >= 2)
            Log("crash: %s address %08lx", e->ExceptionInformation[0] == 0 ? "read" : e->ExceptionInformation[0] == 8 ? "execute" : "write",
                static_cast<DWORD>(e->ExceptionInformation[1]));
        Log("crash: eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx ebp %08lx esp %08lx", c->Eax, c->Ebx, c->Ecx, c->Edx,
            c->Esi, c->Edi, c->Ebp, c->Esp);
        // Frame chain (functions that keep a frame pointer), then everything on the stack that
        // looks like a return address.
        // Only committed, readable stack memory is walked (a broken esp/ebp must not crash the report).
        MEMORY_BASIC_INFORMATION frames;
        if (!VirtualQuery(reinterpret_cast<void*>(static_cast<UINT_PTR>(c->Esp)), &frames, sizeof frames) || frames.State != MEM_COMMIT ||
            (frames.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(frames.Protect & (PAGE_READWRITE | PAGE_READONLY | PAGE_EXECUTE_READWRITE)))
        {
            Log("crash: stack at %08lx not readable", c->Esp);
            return;
        }
        const char* low = reinterpret_cast<const char*>(static_cast<UINT_PTR>(c->Esp));
        const char* high = static_cast<const char*>(frames.BaseAddress) + frames.RegionSize;
        const DWORD* bp = reinterpret_cast<const DWORD*>(static_cast<UINT_PTR>(c->Ebp));
        for (int depth = 0; depth < 24 && reinterpret_cast<const char*>(bp) >= low && reinterpret_cast<const char*>(bp) < high - 8;
             depth++)
        {
            char text[MAX_PATH + 16] = "?";
            Describe(bp[1], text, sizeof text);
            Log("crash:   frame %08lx %s", bp[1], text);
            const DWORD* up = reinterpret_cast<const DWORD*>(static_cast<UINT_PTR>(bp[0]));
            if (up <= bp) break;
            bp = up;
        }
        const DWORD* sp = reinterpret_cast<const DWORD*>(static_cast<UINT_PTR>(c->Esp));
        const DWORD* end = reinterpret_cast<const DWORD*>(high);
        for (int found = 0; sp < end && found < 24; sp++)
        {
            char text[MAX_PATH + 16];
            if (!Describe(*sp, text, sizeof text)) continue;
            Log("crash:   [esp+%03x] %08lx %s", static_cast<unsigned>((sp - reinterpret_cast<const DWORD*>(static_cast<UINT_PTR>(c->Esp))) * 4),
                *sp, text);
            found++;
        }
    }
}

// The report itself must never take the process down (it runs inside exception handlers).
void SafeReport(EXCEPTION_POINTERS* info)
{
    __try
    {
        Report(info);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("crash: (report incomplete)");
    }
}

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* info)
{
    static LONG reported;
    if (InterlockedExchange(&reported, 1) == 0) SafeReport(info);
    return g_gameFilter ? g_gameFilter(info) : EXCEPTION_CONTINUE_SEARCH;
}

LPTOP_LEVEL_EXCEPTION_FILTER WINAPI HookSetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter)
{
    LPTOP_LEVEL_EXCEPTION_FILTER previous = g_gameFilter;
    g_gameFilter = filter;
    return previous;
}

// Access violations are also reported when they happen (first chance), because a filter installed
// later by another module would hide the crash. Handled ones are rare; the first few are logged.
LONG WINAPI FirstChance(EXCEPTION_POINTERS* info)
{
    static LONG count;
    DWORD code = info->ExceptionRecord->ExceptionCode;
    if ((code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_STACK_OVERFLOW || code == EXCEPTION_ILLEGAL_INSTRUCTION) &&
        InterlockedIncrement(&count) <= 4)
    {
        Log("crash: first-chance exception:");
        SafeReport(info);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
}  // namespace

void InstallCrashLog()
{
    AddVectoredExceptionHandler(1, &FirstChance);
    SetUnhandledExceptionFilter(&CrashFilter);
    // The game's own filter goes behind ours instead of replacing it.
    void* original = nullptr;
    PatchGameImport("KERNEL32.dll", "SetUnhandledExceptionFilter", reinterpret_cast<void*>(&HookSetUnhandledExceptionFilter), &original);
}
