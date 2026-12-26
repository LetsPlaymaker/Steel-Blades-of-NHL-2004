// Test input: STEELBLADES_AUTOKEY=<DIK code>,<seconds> presses one key for 150 ms every <seconds>
// on the game's DirectInput keyboard (e.g. 0x1C,20: Enter, to go on past intermissions and the end
// of a match in an unattended test). The key exists only inside the game: no window messages, no
// real keyboard. Without the variable nothing is changed.
#define DIRECTINPUT_VERSION 0x0700
#include "d3d8impl.h"
#include <dinput.h>

namespace {
using CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, LPDIRECTINPUTA*, LPUNKNOWN);
using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirectInputA*, REFGUID, LPDIRECTINPUTDEVICEA*, LPUNKNOWN);
using AcquireFn = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDeviceA*);
using StateFn = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDeviceA*, DWORD, LPVOID);
using DataFn = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDeviceA*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);

CreateFn g_create;
CreateDeviceFn g_createDevice;
AcquireFn g_acquire;
StateFn g_getState;
DataFn g_getData;
IDirectInputDeviceA* g_keyboard;
DWORD g_key, g_intervalMs, g_start, g_sequence;
volatile DWORD g_pressAt;  // AutoKeyPressNow
bool g_down;  // the state reported last through GetDeviceData

bool KeyDownNow()
{
    if (g_pressAt && GetTickCount() - g_pressAt < 150) return true;
    DWORD t = GetTickCount() - g_start;
    return t >= g_intervalMs && t % g_intervalMs < 150;
}

void PatchSlot(void* object, int slot, void* hook, void** original)
{
    void** vtable = *static_cast<void***>(object);
    if (vtable[slot] == hook) return;
    DWORD old;
    VirtualProtect(&vtable[slot], sizeof(void*), PAGE_READWRITE, &old);
    *original = vtable[slot];
    vtable[slot] = hook;
    VirtualProtect(&vtable[slot], sizeof(void*), old, &old);
}

HRESULT STDMETHODCALLTYPE HookAcquire(IDirectInputDeviceA* d)
{
    HRESULT hr = g_acquire(d);
    return d == g_keyboard ? DI_OK : hr;  // on the hidden test desktop the window is never in front
}

HRESULT STDMETHODCALLTYPE HookGetDeviceState(IDirectInputDeviceA* d, DWORD size, LPVOID data)
{
    HRESULT hr = g_getState(d, size, data);
    if (d != g_keyboard) return hr;
    if (FAILED(hr)) memset(data, 0, size);
    if (KeyDownNow() && g_key < size) static_cast<BYTE*>(data)[g_key] = 0x80;
    return DI_OK;
}

HRESULT STDMETHODCALLTYPE HookGetDeviceData(IDirectInputDeviceA* d, DWORD size, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD flags)
{
    if (d != g_keyboard) return g_getData(d, size, data, count, flags);
    DWORD capacity = count ? *count : 0;
    HRESULT hr = g_getData(d, size, data, count, flags);
    if (FAILED(hr) && count) *count = 0;
    bool down = KeyDownNow();
    if (down != g_down && count && data && *count < capacity && !(flags & DIGDD_PEEK))
    {
        auto* e = reinterpret_cast<DIDEVICEOBJECTDATA*>(reinterpret_cast<BYTE*>(data) + *count * size);
        memset(e, 0, size);
        e->dwOfs = g_key;
        e->dwData = down ? 0x80 : 0;
        e->dwTimeStamp = GetTickCount();
        e->dwSequence = ++g_sequence;
        (*count)++;
        g_down = down;
        Log("test: autokey 0x%02lx %s", g_key, down ? "down" : "up");
    }
    return DI_OK;
}

HRESULT STDMETHODCALLTYPE HookCreateDevice(IDirectInputA* di, REFGUID guid, LPDIRECTINPUTDEVICEA* device, LPUNKNOWN outer)
{
    HRESULT hr = g_createDevice(di, guid, device, outer);
    if (SUCCEEDED(hr) && device && *device && IsEqualGUID(guid, GUID_SysKeyboard))
    {
        g_keyboard = *device;
        PatchSlot(g_keyboard, 7, reinterpret_cast<void*>(&HookAcquire), reinterpret_cast<void**>(&g_acquire));
        PatchSlot(g_keyboard, 9, reinterpret_cast<void*>(&HookGetDeviceState), reinterpret_cast<void**>(&g_getState));
        PatchSlot(g_keyboard, 10, reinterpret_cast<void*>(&HookGetDeviceData), reinterpret_cast<void**>(&g_getData));
        Log("test: autokey on keyboard device %p", g_keyboard);
    }
    return hr;
}

HRESULT WINAPI HookDirectInputCreateA(HINSTANCE inst, DWORD version, LPDIRECTINPUTA* out, LPUNKNOWN outer)
{
    HRESULT hr = g_create(inst, version, out, outer);
    if (SUCCEEDED(hr) && out && *out)
        PatchSlot(*out, 3, reinterpret_cast<void*>(&HookCreateDevice), reinterpret_cast<void**>(&g_createDevice));
    return hr;
}
}  // namespace

// A press at once (tests that need the key at a moment of the game, e.g. during a fight).
void AutoKeyPressNow()
{
    if (g_key) g_pressAt = GetTickCount() | 1;
}

void InstallAutoKey()
{
    char value[32] = {};
    if (!GetEnvironmentVariableA("STEELBLADES_AUTOKEY", value, sizeof value)) return;
    char* rest = nullptr;
    g_key = strtoul(value, &rest, 0);
    g_intervalMs = (rest && *rest == ',' ? strtoul(rest + 1, nullptr, 10) : 20) * 1000;
    if (!g_key || g_key > 255 || !g_intervalMs) return;
    g_start = GetTickCount();
    void* original = nullptr;
    if (PatchGameImport("DINPUT.dll", "DirectInputCreateA", reinterpret_cast<void*>(&HookDirectInputCreateA), &original))
        g_create = reinterpret_cast<CreateFn>(original);
    Log("test: autokey 0x%02lx every %lu s%s", g_key, g_intervalMs / 1000, g_create ? "" : " (DirectInputCreateA not found)");
}
