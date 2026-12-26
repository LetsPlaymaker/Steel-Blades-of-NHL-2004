// Test helper: a hardware data breakpoint (debug register DR0) on one address in every thread of
// the game. Each access (write, or read/write) logs the code address that made it and the game
// addresses on the stack; at most 40 hits. Started by the menu tour verb "watch <hex address> [rw]".
#include <windows.h>
#include <tlhelp32.h>
#include "d3d8impl.h"

namespace
{
volatile LONG g_hits;
PVOID g_handler;

// Execution trace (STEELBLADES_TRACE=<hex>[,<hex>...], up to 3 code addresses in DR1..DR3): each
// time one runs, the first 8 calls and then every 50th are logged with the callers on the stack.
DWORD g_trace[4];
volatile LONG g_traceHits[4];

bool TraceHit(EXCEPTION_POINTERS* e)
{
    DWORD dr6 = static_cast<DWORD>(e->ContextRecord->Dr6);
    for (int i = 1; i < 4; i++)
    {
        if (!g_trace[i] || !(dr6 & (1u << i))) continue;
        e->ContextRecord->Dr6 = 0;
        e->ContextRecord->EFlags |= 0x10000;  // resume flag: run the instruction this time
        LONG n = InterlockedIncrement(&g_traceHits[i]);
        if (n <= 8 || n % 50 == 0)
        {
            const DWORD* sp = reinterpret_cast<const DWORD*>(static_cast<UINT_PTR>(e->ContextRecord->Esp));
            char line[256];
            int len = sprintf_s(line, "trace: %08lx call %ld (thread %lu) args %08lx %08lx ecx %08lx, callers", g_trace[i], n, GetCurrentThreadId(),
                                sp[1], sp[2], static_cast<DWORD>(e->ContextRecord->Ecx));
            for (int k = 0, found = 0; k < 64 && found < 5; k++)
            {
                DWORD v = sp[k];
                if (v < 0x401000 || v > 0x6F0000) continue;
                len += sprintf_s(line + len, sizeof line - len, " %08lx", v);
                found++;
            }
            Log("%s", line);
        }
        return true;
    }
    return false;
}

LONG CALLBACK WatchHandler(EXCEPTION_POINTERS* e)
{
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    if (TraceHit(e)) return EXCEPTION_CONTINUE_EXECUTION;
    if (!(e->ContextRecord->Dr6 & 1))
    {
        if (!g_handler) return EXCEPTION_CONTINUE_SEARCH;
        e->ContextRecord->Dr6 = 0;  // a stale debug event of the watch: ignore
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    e->ContextRecord->Dr6 = 0;
    LONG n = InterlockedIncrement(&g_hits);
    if (n <= 40)
    {
        const DWORD* sp = reinterpret_cast<const DWORD*>(static_cast<UINT_PTR>(e->ContextRecord->Esp));
        char line[256];
        int len = sprintf_s(line, "watch: hit %ld at %08lx (thread %lu) value %08lx, stack", n, e->ContextRecord->Eip, GetCurrentThreadId(),
                            *reinterpret_cast<const DWORD*>(static_cast<UINT_PTR>(e->ContextRecord->Dr0)));
        for (int i = 0, found = 0; i < 64 && found < 6; i++)
        {
            DWORD v = sp[i];
            if (v < 0x401000 || v > 0x6F0000) continue;
            len += sprintf_s(line + len, sizeof line - len, " %08lx", v);
            found++;
        }
        Log("%s", line);
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}

void ArmTrace(HANDLE thread)
{
    CONTEXT c = {};
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(thread, &c)) return;
    DWORD* regs[4] = {nullptr, reinterpret_cast<DWORD*>(&c.Dr1), reinterpret_cast<DWORD*>(&c.Dr2), reinterpret_cast<DWORD*>(&c.Dr3)};
    for (int i = 1; i < 4; i++)
    {
        if (!g_trace[i]) continue;
        *regs[i] = g_trace[i];
        // Li = 1, RWi = 00 (execution), LENi = 00
        c.Dr7 = (c.Dr7 & ~(3ul << (2 * i)) & ~(0xFul << (16 + 4 * i))) | (1ul << (2 * i));
    }
    SetThreadContext(thread, &c);
}

void Arm(HANDLE thread, DWORD address, bool readsToo)
{
    CONTEXT c = {};
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(thread, &c)) return;
    c.Dr0 = address;
    // L0 = 1; RW0 = 01 (write) or 11 (read/write); LEN0 = 11 (4 bytes)
    c.Dr7 = (c.Dr7 & ~0xF0003ul) | 1ul | ((readsToo ? 3ul : 1ul) << 16) | (3ul << 18);
    SetThreadContext(thread, &c);
}
}  // namespace

void WatchAddress(DWORD address, bool readsToo)
{
    if (!g_handler) g_handler = AddVectoredExceptionHandler(1, WatchHandler);
    g_hits = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te = {sizeof te};
    int armed = 0;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
    {
        if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == GetCurrentThreadId()) continue;
        HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
        if (!t) continue;
        SuspendThread(t);
        Arm(t, address, readsToo);
        ResumeThread(t);
        CloseHandle(t);
        armed++;
    }
    CloseHandle(snap);
    // The calling thread cannot set its own debug registers while running: a helper does it.
    struct Job { HANDLE thread; DWORD address; bool reads; } job{nullptr, address, readsToo};
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &job.thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    HANDLE helper = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
        auto* j = static_cast<Job*>(p);
        SuspendThread(j->thread);
        Arm(j->thread, j->address, j->reads);
        ResumeThread(j->thread);
        return 0;
    }, &job, 0, nullptr);
    WaitForSingleObject(helper, 2000);
    CloseHandle(helper);
    CloseHandle(job.thread);
    Log("watch: %08lx (%s) armed in %d other threads and this one", address, readsToo ? "reads and writes" : "writes", armed);
}

void TraceInstall()
{
    char v[128] = {};
    if (!GetEnvironmentVariableA("STEELBLADES_TRACE", v, sizeof v)) return;
    char* p = v;
    for (int i = 1; i < 4 && *p; i++)
    {
        g_trace[i] = strtoul(p, &p, 16);
        while (*p == ',' || *p == ' ') p++;
    }
    if (!g_handler) g_handler = AddVectoredExceptionHandler(1, WatchHandler);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te = {sizeof te};
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
    {
        if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == GetCurrentThreadId()) continue;
        if (HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID))
        {
            SuspendThread(t);
            ArmTrace(t);
            ResumeThread(t);
            CloseHandle(t);
        }
    }
    CloseHandle(snap);
    HANDLE self = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE, DUPLICATE_SAME_ACCESS);
    HANDLE helper = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
        HANDLE t = static_cast<HANDLE>(p);
        SuspendThread(t);
        ArmTrace(t);
        ResumeThread(t);
        return 0;
    }, self, 0, nullptr);
    WaitForSingleObject(helper, 2000);
    CloseHandle(helper);
    CloseHandle(self);
    Log("trace: %08lx %08lx %08lx armed", g_trace[1], g_trace[2], g_trace[3]);
}
