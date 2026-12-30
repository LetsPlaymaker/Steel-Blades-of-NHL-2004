// Steel Blades d3d8.dll: optional diagnostic trace of the game's file access.
// Active only when the environment variable STEELBLADES_TRACE_FILES is set; it patches the
// import table of the game executable and logs every file the game tries to open.
#include "d3d8impl.h"

namespace
{
decltype(&CreateFileA) g_createFileA;
decltype(&GetFileAttributesA) g_getFileAttributesA;
decltype(&FindFirstFileA) g_findFirstFileA;
decltype(&CreateFileW) g_createFileW;
decltype(&GetFileAttributesW) g_getFileAttributesW;
decltype(&GetFileAttributesExW) g_getFileAttributesExW;

HANDLE WINAPI TraceCreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    HANDLE h = g_createFileW(name, access, share, sa, disp, flags, tmpl);
    DWORD err = GetLastError();
    Log("file: CreateFileW %ls access %lx disp %lu -> %s (%lu)", name ? name : L"(null)", access, disp,
        h == INVALID_HANDLE_VALUE ? "FAIL" : "ok", h == INVALID_HANDLE_VALUE ? err : 0);
    SetLastError(err);
    return h;
}

DWORD WINAPI TraceGetFileAttributesW(LPCWSTR name)
{
    DWORD a = g_getFileAttributesW(name);
    DWORD err = GetLastError();
    Log("file: GetFileAttributesW %ls -> %lx", name ? name : L"(null)", a);
    SetLastError(err);
    return a;
}

BOOL WINAPI TraceGetFileAttributesExW(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info)
{
    BOOL ok = g_getFileAttributesExW(name, level, info);
    DWORD err = GetLastError();
    Log("file: GetFileAttributesExW %ls -> %s", name ? name : L"(null)", ok ? "ok" : "FAIL");
    SetLastError(err);
    return ok;
}

// STEELBLADES_TRACE_READS: reads of the game's sound archives (DITTIES.VIV, AUDPBPE.BIG, AUDRINKE.BIG, *.ASF) and the match overlays with the player pictures (UGI\GAMEDATA.VIV) that do not continue
// the previous one, with their offset: which song or ditty is streamed when.
decltype(&ReadFile) g_readFile;
struct Traced
{
    HANDLE handle;
    char name[24];
    LONGLONG next;
};
Traced g_traced[32];
SRWLOCK g_tracedLock = SRWLOCK_INIT;

void TrackHandle(HANDLE h, LPCSTR name)
{
    if (!g_readFile || h == INVALID_HANDLE_VALUE || !name) return;
    const char* base = strrchr(name, '\\');
    base = base ? base + 1 : name;
    size_t n = strlen(base);
    if (!(_stricmp(base, "DITTIES.VIV") == 0 || _stricmp(base, "AUDPBPE.BIG") == 0 || _stricmp(base, "AUDRINKE.BIG") == 0 || _stricmp(base, "GAMEDATA.VIV") == 0 || (n > 4 && _stricmp(base + n - 4, ".ASF") == 0))) return;
    AcquireSRWLockExclusive(&g_tracedLock);
    for (auto& t : g_traced)
        if (!t.handle || t.handle == h)
        {
            t.handle = h;
            strncpy_s(t.name, base, _TRUNCATE);
            t.next = -1;
            break;
        }
    ReleaseSRWLockExclusive(&g_tracedLock);
}

BOOL WINAPI TraceReadFile(HANDLE h, LPVOID buf, DWORD len, LPDWORD got, LPOVERLAPPED ov)
{
    LONGLONG at = -1;
    Traced* hit = nullptr;
    AcquireSRWLockShared(&g_tracedLock);
    for (auto& t : g_traced)
        if (t.handle == h) hit = &t;
    ReleaseSRWLockShared(&g_tracedLock);
    if (hit)
    {
        if (ov) at = static_cast<LONGLONG>(ov->OffsetHigh) << 32 | ov->Offset;
        else
        {
            LARGE_INTEGER zero{}, pos{};
            if (SetFilePointerEx(h, zero, &pos, FILE_CURRENT)) at = pos.QuadPart;
        }
        if (at != hit->next) Log("read: %s at %lld (%lu bytes)", hit->name, at, len);
        hit->next = at + len;
    }
    return g_readFile(h, buf, len, got, ov);
}

HANDLE WINAPI TraceCreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    HANDLE h = g_createFileA(name, access, share, sa, disp, flags, tmpl);
    DWORD err = GetLastError();
    TrackHandle(h, name);
    Log("file: CreateFile %s access %lx disp %lu -> %s (%lu)", name ? name : "(null)", access, disp,
        h == INVALID_HANDLE_VALUE ? "FAIL" : "ok", h == INVALID_HANDLE_VALUE ? err : 0);
    SetLastError(err);
    return h;
}

DWORD WINAPI TraceGetFileAttributesA(LPCSTR name)
{
    DWORD a = g_getFileAttributesA(name);
    DWORD err = GetLastError();
    Log("file: GetFileAttributes %s -> %lx", name ? name : "(null)", a);
    SetLastError(err);
    return a;
}

HANDLE WINAPI TraceFindFirstFileA(LPCSTR name, LPWIN32_FIND_DATAA data)
{
    HANDLE h = g_findFirstFileA(name, data);
    DWORD err = GetLastError();
    Log("file: FindFirstFile %s -> %s", name ? name : "(null)", h == INVALID_HANDLE_VALUE ? "FAIL" : "ok");
    SetLastError(err);
    return h;
}

void PatchImport(HMODULE module, const char* dll, const char* function, void* replacement, void** original);

// Later-loaded modules (the HTML front end) get the same patches; a helper thread checks for them.
DWORD WINAPI PatchLateModules(LPVOID)
{
    const char* names[] = {"BrowserEngine_pc_z.dll", "becontrols_pc_z.dll", "urlmon.dll", "mshtml.dll", "ieframe.dll", "iertutil.dll"};
    bool done[6] = {};
    for (int round = 0; round < 1200; round++)
    {
        for (int i = 0; i < 6; i++)
        {
            if (done[i]) continue;
            HMODULE m = GetModuleHandleA(names[i]);
            if (!m) continue;
            done[i] = true;
            for (const char* k : {"KERNEL32.dll", "api-ms-win-core-file-l1-1-0.dll", "api-ms-win-core-file-l1-2-0.dll", "KERNELBASE.dll"})
            {
                void* dummy = nullptr;
                PatchImport(m, k, "CreateFileW", reinterpret_cast<void*>(&TraceCreateFileW), g_createFileW ? &dummy : reinterpret_cast<void**>(&g_createFileW));
                PatchImport(m, k, "CreateFileA", reinterpret_cast<void*>(&TraceCreateFileA), g_createFileA ? &dummy : reinterpret_cast<void**>(&g_createFileA));
                PatchImport(m, k, "GetFileAttributesW", reinterpret_cast<void*>(&TraceGetFileAttributesW), g_getFileAttributesW ? &dummy : reinterpret_cast<void**>(&g_getFileAttributesW));
                PatchImport(m, k, "GetFileAttributesExW", reinterpret_cast<void*>(&TraceGetFileAttributesExW), g_getFileAttributesExW ? &dummy : reinterpret_cast<void**>(&g_getFileAttributesExW));
            }
            Log("file trace: patched %s", names[i]);
        }
        Sleep(50);
    }
    return 0;
}

void PatchImport(HMODULE module, const char* dll, const char* function, void* replacement, void** original)
{
    auto* base = reinterpret_cast<BYTE*>(module);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; imp++)
    {
        if (_stricmp(reinterpret_cast<char*>(base + imp->Name), dll) != 0 || !imp->OriginalFirstThunk) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++)
        {
            // "#n" selects an import by ordinal.
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
            {
                if (function[0] != '#' || IMAGE_ORDINAL(names->u1.Ordinal) != strtoul(function + 1, nullptr, 10)) continue;
            }
            else
            {
                auto* byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
                if (function[0] == '#' || strcmp(byName->Name, function) != 0) continue;
            }
            DWORD old;
            VirtualProtect(&slots->u1.Function, sizeof(void*), PAGE_READWRITE, &old);
            *original = reinterpret_cast<void*>(slots->u1.Function);
            slots->u1.Function = reinterpret_cast<ULONG_PTR>(replacement);
            VirtualProtect(&slots->u1.Function, sizeof(void*), old, &old);
            return;
        }
    }
}
}  // namespace

void InstallFileTrace()
{
    if (!GetEnvironmentVariableA("STEELBLADES_TRACE_FILES", nullptr, 0)) return;
    HMODULE game = GetModuleHandleA(nullptr);
    PatchImport(game, "KERNEL32.dll", "CreateFileA", reinterpret_cast<void*>(&TraceCreateFileA), reinterpret_cast<void**>(&g_createFileA));
    PatchImport(game, "KERNEL32.dll", "GetFileAttributesA", reinterpret_cast<void*>(&TraceGetFileAttributesA), reinterpret_cast<void**>(&g_getFileAttributesA));
    PatchImport(game, "KERNEL32.dll", "FindFirstFileA", reinterpret_cast<void*>(&TraceFindFirstFileA), reinterpret_cast<void**>(&g_findFirstFileA));
    if (GetEnvironmentVariableA("STEELBLADES_TRACE_READS", nullptr, 0))
        PatchImport(game, "KERNEL32.dll", "ReadFile", reinterpret_cast<void*>(&TraceReadFile), reinterpret_cast<void**>(&g_readFile));
    // Real originals for the late patches, so a module that is patched first still calls the system.
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    if (!g_createFileA) g_createFileA = reinterpret_cast<decltype(&CreateFileA)>(GetProcAddress(k32, "CreateFileA"));
    g_createFileW = reinterpret_cast<decltype(&CreateFileW)>(GetProcAddress(k32, "CreateFileW"));
    g_getFileAttributesW = reinterpret_cast<decltype(&GetFileAttributesW)>(GetProcAddress(k32, "GetFileAttributesW"));
    g_getFileAttributesExW = reinterpret_cast<decltype(&GetFileAttributesExW)>(GetProcAddress(k32, "GetFileAttributesExW"));
    CloseHandle(CreateThread(nullptr, 0, PatchLateModules, nullptr, 0, nullptr));
    Log("file trace enabled (CreateFileA %p, GetFileAttributesA %p, FindFirstFileA %p)", g_createFileA, g_getFileAttributesA, g_findFirstFileA);
}

bool PatchGameImport(const char* dll, const char* function, void* replacement, void** original)
{
    *original = nullptr;
    PatchImport(GetModuleHandleA(nullptr), dll, function, replacement, original);
    return *original != nullptr;
}

bool PatchModuleImport(HMODULE module, const char* dll, const char* function, void* replacement, void** original)
{
    *original = nullptr;
    PatchImport(module, dll, function, replacement, original);
    return *original != nullptr;
}
