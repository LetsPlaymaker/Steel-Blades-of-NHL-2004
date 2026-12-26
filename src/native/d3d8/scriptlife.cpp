// Lifetime of script objects the game reads from the HTML menu.
//
// nhl2004.exe reads properties of menu objects through IDispatch::Invoke into a VARIANT, calls
// VariantClear and only then uses (or AddRefs) the object pointer it took out of the VARIANT
// (helpers at 0x4546F0 and 0x454740, used by the season, playoff and tournament screens). With the
// JScript engine of 2003 the object stayed alive through its owner. The JScript engine of current
// Windows hands out a fresh wrapper whose only reference is the one in the VARIANT, so the game
// used a freed object and crashed when entering Season Central (jscript9.dll, read of 0x54).
//
// Fix: when the game clears a VARIANT that holds an object, the Release is postponed by a moment
// on the same thread. Nothing else changes; the borrowed pointer stays valid while the game uses it.
#include "d3d8impl.h"
#include <oleauto.h>
#include <vector>

namespace {
decltype(&VariantClear) g_variantClear;

struct Pending
{
    IUnknown* object;
    DWORD thread;
    DWORD due;
};
std::vector<Pending> g_pending;  // guarded by g_lock; each object is released on its own thread
CRITICAL_SECTION g_lock;

constexpr DWORD kDelayMs = 1000;

void ReleaseDue(DWORD now, DWORD thread)
{
    std::vector<IUnknown*> due;
    EnterCriticalSection(&g_lock);
    for (size_t i = 0; i < g_pending.size();)
    {
        if (g_pending[i].thread == thread && static_cast<int>(now - g_pending[i].due) >= 0)
        {
            due.push_back(g_pending[i].object);
            g_pending[i] = g_pending.back();
            g_pending.pop_back();
        }
        else
            i++;
    }
    LeaveCriticalSection(&g_lock);
    for (IUnknown* o : due) o->Release();  // outside the lock: a Release can run script code
}

HRESULT WINAPI HookVariantClear(VARIANTARG* v)
{
    DWORD now = GetTickCount(), thread = GetCurrentThreadId();
    ReleaseDue(now, thread);
    if (v && (v->vt == VT_DISPATCH || v->vt == VT_UNKNOWN) && v->punkVal)
    {
        EnterCriticalSection(&g_lock);
        g_pending.push_back({v->punkVal, thread, now + kDelayMs});
        LeaveCriticalSection(&g_lock);
        v->vt = VT_EMPTY;
        v->punkVal = nullptr;
        return S_OK;
    }
    return g_variantClear(v);
}
}  // namespace

void InstallScriptLifetime()
{
    InitializeCriticalSection(&g_lock);
    void* original = nullptr;
    if (PatchGameImport("OLEAUT32.dll", "#9", reinterpret_cast<void*>(&HookVariantClear), &original) ||
        PatchGameImport("OLEAUT32.dll", "VariantClear", reinterpret_cast<void*>(&HookVariantClear), &original))
        g_variantClear = reinterpret_cast<decltype(&VariantClear)>(original);
    Log("script objects: %s", g_variantClear ? "release after use" : "VariantClear import not found");
}
