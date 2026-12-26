// Text conversion of the game.
//
// EA's texts (localise\front.*, team names, arena names) are Windows-1252: German umlauts, and
// "NY Islanders\xAE", "Dynasty Mode\x99". nhl2004.exe converts them with CP_THREAD_ACP, the ANSI
// code page of the thread's locale. On a PC whose user locale is a custom one (LCID 0x0C00, e.g.
// "English (Germany)", common today) that locale has no ANSI code page and every byte above 0x7F
// became U+FFFD: "NY Islanders�" in Season Central. On a Central European locale (1250) the
// same bytes would turn into wrong letters. The game's conversions with CP_THREAD_ACP now use
// Windows-1252, the code page EA wrote the texts in. Other code pages are passed through.
//
// STEELBLADES_TRACE_TEXT=1 also logs every distinct (caller, code page) pair of conversions whose
// input holds bytes above 0x7F, with a short sample of the text.
#include "d3d8impl.h"
#include <intrin.h>
#include <set>
#include <utility>

namespace {
constexpr UINT kGameCodePage = 1252;

decltype(&MultiByteToWideChar) g_mbtowc;
decltype(&WideCharToMultiByte) g_wctomb;
bool g_trace;
CRITICAL_SECTION g_lock;
std::set<std::pair<void*, UINT>> g_seen;

UINT GameCodePage(UINT cp) { return cp == CP_THREAD_ACP ? kGameCodePage : cp; }

void TraceOnce(void* caller, UINT cp, const char* src, int n, bool replaced)
{
    EnterCriticalSection(&g_lock);
    bool first = g_seen.insert({caller, cp}).second;
    LeaveCriticalSection(&g_lock);
    if (!first) return;
    char sample[64] = {};
    int k = 0;
    for (int i = 0; i < n && k < 60; i++)
    {
        unsigned char c = static_cast<unsigned char>(src[i]);
        if (c >= 0x20 && c < 0x7F) sample[k++] = static_cast<char>(c);
        else { if (k > 54) break; k += wsprintfA(sample + k, "<%02X>", c); }
    }
    Log("text: MultiByteToWideChar from %p code page %u (uses %u) -> %s, thread locale %04lx: %s", caller, cp,
        GameCodePage(cp), replaced ? "U+FFFD" : "ok", GetThreadLocale(), sample);
}

void LogGameString(int id)
{
    __try
    {
        const char* t = reinterpret_cast<const char*(__cdecl*)(int, int)>(0x46FC60)(0, id);
        char buf[64] = {};
        for (int i = 0; i < 60 && t[i]; i++) buf[i] = (t[i] >= 0x20 && t[i] < 0x7F) ? t[i] : '?';
        Log("text:   string %04x at %p: %s", id, t, buf);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("text:   string %04x: unreadable", id); }
}

// The game sometimes hands over a string pointer that points nowhere (SM-liiga select screen). The
// conversion then reads unmapped memory; here it fails with "no text" instead, and the caller is logged.
int GuardedConvert(UINT cp, DWORD flags, LPCCH src, int srcLen, LPWSTR dst, int dstLen, void* caller)
{
    __try
    {
        return g_mbtowc(cp, flags, src, srcLen, dst, dstLen);
    }
    __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
    {
        static LONG logged;
        if (InterlockedIncrement(&logged) <= 10)
            Log("text: MultiByteToWideChar from %p with an unreadable string %p (length %d): returned no text",
                caller, src, srcLen);
        if (logged <= 3)
        {
            // Return addresses into the game's code on the stack: the path that produced the pointer.
            char line[512];
            int k = wsprintfA(line, "text:   stack:");
            DWORD* sp = reinterpret_cast<DWORD*>(_AddressOfReturnAddress());
            for (int i = 0; i < 200 && k < 480; i++)
                if (sp[i] >= 0x401000 && sp[i] < 0x6D0000) k += wsprintfA(line + k, " %08lx", sp[i]);
            Log("%s", line);
            for (int id = 0xB7B; id <= 0xB7F; id++) LogGameString(id);
            for (int id = 0x127B; id <= 0x1281; id++) LogGameString(id);
        }
        if (dst && dstLen > 0) dst[0] = 0;
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
}

int WINAPI HookMultiByteToWideChar(UINT cp, DWORD flags, LPCCH src, int srcLen, LPWSTR dst, int dstLen)
{
    int result = GuardedConvert(GameCodePage(cp), flags, src, srcLen, dst, dstLen, _ReturnAddress());
    if (g_trace && src && dst && dstLen > 0 && result > 0)
    {
        int n = srcLen >= 0 ? srcLen : lstrlenA(src);
        bool high = false, replaced = false;
        for (int i = 0; i < n && !high; i++) high = static_cast<unsigned char>(src[i]) >= 0x80;
        for (int i = 0; i < result && i < dstLen; i++) replaced |= dst[i] == 0xFFFD;
        if (high) TraceOnce(_ReturnAddress(), cp, src, n, replaced);
    }
    return result;
}

int WINAPI HookWideCharToMultiByte(UINT cp, DWORD flags, LPCWCH src, int srcLen, LPSTR dst, int dstLen,
                                   LPCCH defaultChar, LPBOOL usedDefault)
{
    return g_wctomb(GameCodePage(cp), flags, src, srcLen, dst, dstLen, defaultChar, usedDefault);
}
}  // namespace

void InstallTextCodePage()
{
    char v[8] = {};
    g_trace = GetEnvironmentVariableA("STEELBLADES_TRACE_TEXT", v, sizeof v) && v[0] == '1';
    InitializeCriticalSection(&g_lock);
    void* original = nullptr;
    if (PatchGameImport("KERNEL32.dll", "MultiByteToWideChar", reinterpret_cast<void*>(&HookMultiByteToWideChar), &original))
        g_mbtowc = reinterpret_cast<decltype(&MultiByteToWideChar)>(original);
    original = nullptr;
    if (PatchGameImport("KERNEL32.dll", "WideCharToMultiByte", reinterpret_cast<void*>(&HookWideCharToMultiByte), &original))
        g_wctomb = reinterpret_cast<decltype(&WideCharToMultiByte)>(original);
    char ansi[16] = {};
    GetLocaleInfoA(GetThreadLocale(), LOCALE_IDEFAULTANSICODEPAGE, ansi, sizeof ansi);
    Log("text: game texts as code page %u (thread locale %04lx has ANSI code page %s)%s%s%s", kGameCodePage,
        GetThreadLocale(), ansi, g_mbtowc ? "" : ", MultiByteToWideChar import not found",
        g_wctomb ? "" : ", WideCharToMultiByte import not found", g_trace ? ", trace on" : "");
}
