// DirectInput 7 on DirectInput 8. The game asks DINPUT.dll (DirectInputCreateA, version 0x700) for
// its keyboard, mouse and joysticks. On some PCs Windows' old DirectInput crashes while it lists
// the USB/HID devices at start (a player log of 2026-12-29: access violations in ntdll's heap
// under DINPUT.dll -> SETUPAPI/HID.DLL, during EnumDevices and the next CreateDevice; the original
// NHL 2004 crashed the same way there). Here the game gets an IDirectInputA that does the work with
// dinput8.dll, the DirectInput every newer game uses: the old device code of DINPUT.dll never runs.
// gamepad.cpp and autokey.cpp patch the method tables of these objects as before (same slots).
// steelblades.ini [input] dinput8=0 goes back to Windows' DINPUT.dll.
#define DIRECTINPUT_VERSION 0x0800
#include "d3d8impl.h"
#include <dinput.h>
#include <vector>

namespace {
using CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, void**, LPUNKNOWN);
using Create8Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);

CreateFn g_legacyCreate;  // DINPUT.dll's DirectInputCreateA
Create8Fn g_create8;

// DirectInput 7 device types (dinput.h defines them only for DIRECTINPUT_VERSION < 0x800).
constexpr DWORD kType7Device = 1, kType7Mouse = 2, kType7Keyboard = 3, kType7Joystick = 4;
constexpr DWORD kJoy7Unknown = 1, kJoy7Traditional = 2, kJoy7Flightstick = 3, kJoy7Gamepad = 4, kJoy7Wheel = 6;

// IIDs of the DirectInput 7 interfaces (dxguid.lib).
const IID kIID_DirectInputA = {0x89521360, 0xAA8A, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const IID kIID_DirectInput2A = {0x5944E662, 0xAA8A, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const IID kIID_DirectInput7A = {0x9A4CB684, 0x236D, 0x11D3, {0x8E, 0x9D, 0x00, 0xC0, 0x4F, 0x68, 0x44, 0xAE}};
const IID kIID_DeviceA = {0x5944E680, 0xC92E, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const IID kIID_Device2A = {0x5944E682, 0xC92E, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const IID kIID_Device7A = {0x57D7C6BC, 0x2356, 0x11D3, {0x8E, 0x9D, 0x00, 0xC0, 0x4F, 0x68, 0x44, 0xAE}};

// The DirectInput 7 type of a DirectInput 8 type; 0: a device DirectInput 7 games do not use
// (remote controls, supplemental devices, pens, vendor HID devices), left out of the device list.
DWORD Type7(DWORD type8)
{
    DWORD hid = type8 & DIDEVTYPE_HID, sub = GET_DIDEVICE_SUBTYPE(type8);
    DWORD t;
    switch (GET_DIDEVICE_TYPE(type8))
    {
    case DI8DEVTYPE_MOUSE: t = kType7Mouse | (sub <= 5 ? sub : 1) << 8; break;
    case DI8DEVTYPE_KEYBOARD: t = kType7Keyboard | sub << 8; break;  // same subtypes
    case DI8DEVTYPE_JOYSTICK: t = kType7Joystick | kJoy7Traditional << 8; break;
    case DI8DEVTYPE_GAMEPAD: t = kType7Joystick | kJoy7Gamepad << 8; break;
    case DI8DEVTYPE_DRIVING: t = kType7Joystick | kJoy7Wheel << 8; break;
    case DI8DEVTYPE_FLIGHT: t = kType7Joystick | kJoy7Flightstick << 8; break;
    case DI8DEVTYPE_1STPERSON: t = kType7Joystick | kJoy7Unknown << 8; break;
    default: return 0;
    }
    return t | hid;
}

DWORD Type7Info(DWORD type8)  // for a device that is open already
{
    DWORD t = Type7(type8);
    return t ? t : kType7Device | (type8 & DIDEVTYPE_HID);
}

class Device7 final
{
public:
    explicit Device7(IDirectInputDevice8A* inner) : inner_(inner)
    {
        DIDEVICEINSTANCEA d = {};
        d.dwSize = sizeof d;
        if (SUCCEEDED(inner_->GetDeviceInfo(&d))) strcpy_s(name_, d.tszInstanceName);
    }

    // IUnknown
    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out)
    {
        if (!out) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, kIID_DeviceA) || IsEqualIID(riid, kIID_Device2A) ||
            IsEqualIID(riid, kIID_Device7A))
        {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    virtual ULONG STDMETHODCALLTYPE AddRef() { return InterlockedIncrement(&refs_); }
    virtual ULONG STDMETHODCALLTYPE Release()
    {
        LONG r = InterlockedDecrement(&refs_);
        if (!r)
        {
            inner_->Release();
            delete this;
        }
        return r;
    }
    // IDirectInputDeviceA
    virtual HRESULT STDMETHODCALLTYPE GetCapabilities(LPDIDEVCAPS caps)
    {
        if (!caps || caps->dwSize < sizeof(DIDEVCAPS_DX3) || caps->dwSize > sizeof(DIDEVCAPS)) return DIERR_INVALIDPARAM;
        DIDEVCAPS c = {};
        c.dwSize = sizeof c;
        HRESULT hr = inner_->GetCapabilities(&c);
        if (FAILED(hr)) return hr;
        c.dwDevType = Type7Info(c.dwDevType);
        DWORD size = caps->dwSize;
        memcpy(caps, &c, size);
        caps->dwSize = size;
        return hr;
    }
    virtual HRESULT STDMETHODCALLTYPE EnumObjects(LPDIENUMDEVICEOBJECTSCALLBACKA cb, LPVOID ref, DWORD flags)
    {
        return inner_->EnumObjects(cb, ref, flags);
    }
    virtual HRESULT STDMETHODCALLTYPE GetProperty(REFGUID prop, LPDIPROPHEADER h) { return inner_->GetProperty(prop, h); }
    virtual HRESULT STDMETHODCALLTYPE SetProperty(REFGUID prop, LPCDIPROPHEADER h) { return inner_->SetProperty(prop, h); }
    virtual HRESULT STDMETHODCALLTYPE Acquire() { return inner_->Acquire(); }
    virtual HRESULT STDMETHODCALLTYPE Unacquire() { return inner_->Unacquire(); }
    virtual HRESULT STDMETHODCALLTYPE GetDeviceState(DWORD size, LPVOID data) { return inner_->GetDeviceState(size, data); }
    virtual HRESULT STDMETHODCALLTYPE GetDeviceData(DWORD size, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD flags)
    {
        // DirectInput 8 takes only the full DIDEVICEOBJECTDATA; DirectInput 7 games may pass the
        // DirectX 3 one (without uAppData).
        if (size != sizeof(DIDEVICEOBJECTDATA_DX3)) return inner_->GetDeviceData(size, data, count, flags);
        if (!data || !count) return inner_->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), nullptr, count, flags);
        std::vector<DIDEVICEOBJECTDATA> full(*count ? *count : 1);
        HRESULT hr = inner_->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), full.data(), count, flags);
        if (SUCCEEDED(hr))
            for (DWORD i = 0; i < *count; i++)
                memcpy(reinterpret_cast<BYTE*>(data) + i * size, &full[i], size);
        return hr;
    }
    virtual HRESULT STDMETHODCALLTYPE SetDataFormat(LPCDIDATAFORMAT f)
    {
        HRESULT hr = inner_->SetDataFormat(f);
        if (FAILED(hr)) Log("input: '%s' SetDataFormat -> %08lx", name_, static_cast<unsigned long>(hr));
        return hr;
    }
    virtual HRESULT STDMETHODCALLTYPE SetEventNotification(HANDLE e) { return inner_->SetEventNotification(e); }
    virtual HRESULT STDMETHODCALLTYPE SetCooperativeLevel(HWND w, DWORD flags)
    {
        HRESULT hr = inner_->SetCooperativeLevel(w, flags);
        Log("input: '%s' opened (cooperative level %lx -> %08lx)", name_, flags, static_cast<unsigned long>(hr));
        return hr;
    }
    virtual HRESULT STDMETHODCALLTYPE GetObjectInfo(LPDIDEVICEOBJECTINSTANCEA info, DWORD obj, DWORD how)
    {
        if (!info || info->dwSize < sizeof(DIDEVICEOBJECTINSTANCE_DX3A) || info->dwSize > sizeof(DIDEVICEOBJECTINSTANCEA))
            return DIERR_INVALIDPARAM;
        DIDEVICEOBJECTINSTANCEA o = {};
        o.dwSize = sizeof o;
        HRESULT hr = inner_->GetObjectInfo(&o, obj, how);
        if (FAILED(hr)) return hr;
        DWORD size = info->dwSize;
        memcpy(info, &o, size);
        info->dwSize = size;
        return hr;
    }
    virtual HRESULT STDMETHODCALLTYPE GetDeviceInfo(LPDIDEVICEINSTANCEA info)
    {
        if (!info || info->dwSize < sizeof(DIDEVICEINSTANCE_DX3A) || info->dwSize > sizeof(DIDEVICEINSTANCEA))
            return DIERR_INVALIDPARAM;
        DIDEVICEINSTANCEA d = {};
        d.dwSize = sizeof d;
        HRESULT hr = inner_->GetDeviceInfo(&d);
        if (FAILED(hr)) return hr;
        d.dwDevType = Type7Info(d.dwDevType);
        DWORD size = info->dwSize;
        memcpy(info, &d, size);
        info->dwSize = size;
        return hr;
    }
    virtual HRESULT STDMETHODCALLTYPE RunControlPanel(HWND w, DWORD flags) { return inner_->RunControlPanel(w, flags); }
    virtual HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE, DWORD, REFGUID) { return DI_OK; }  // made by CreateDevice
    // IDirectInputDevice2A
    virtual HRESULT STDMETHODCALLTYPE CreateEffect(REFGUID g, LPCDIEFFECT e, LPDIRECTINPUTEFFECT* out, LPUNKNOWN outer)
    {
        return inner_->CreateEffect(g, e, out, outer);
    }
    virtual HRESULT STDMETHODCALLTYPE EnumEffects(LPDIENUMEFFECTSCALLBACKA cb, LPVOID ref, DWORD type)
    {
        return inner_->EnumEffects(cb, ref, type);
    }
    virtual HRESULT STDMETHODCALLTYPE GetEffectInfo(LPDIEFFECTINFOA info, REFGUID g) { return inner_->GetEffectInfo(info, g); }
    virtual HRESULT STDMETHODCALLTYPE GetForceFeedbackState(LPDWORD s) { return inner_->GetForceFeedbackState(s); }
    virtual HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD c) { return inner_->SendForceFeedbackCommand(c); }
    virtual HRESULT STDMETHODCALLTYPE EnumCreatedEffectObjects(LPDIENUMCREATEDEFFECTOBJECTSCALLBACK cb, LPVOID ref, DWORD f)
    {
        return inner_->EnumCreatedEffectObjects(cb, ref, f);
    }
    virtual HRESULT STDMETHODCALLTYPE Escape(LPDIEFFESCAPE e) { return inner_->Escape(e); }
    virtual HRESULT STDMETHODCALLTYPE Poll() { return inner_->Poll(); }
    virtual HRESULT STDMETHODCALLTYPE SendDeviceData(DWORD size, LPCDIDEVICEOBJECTDATA data, LPDWORD count, DWORD flags)
    {
        if (size != sizeof(DIDEVICEOBJECTDATA_DX3) || !data || !count) return inner_->SendDeviceData(size, data, count, flags);
        std::vector<DIDEVICEOBJECTDATA> full(*count ? *count : 1);
        for (DWORD i = 0; i < *count; i++) memcpy(&full[i], reinterpret_cast<const BYTE*>(data) + i * size, size);
        return inner_->SendDeviceData(sizeof(DIDEVICEOBJECTDATA), full.data(), count, flags);
    }
    // IDirectInputDevice7A
    virtual HRESULT STDMETHODCALLTYPE EnumEffectsInFile(LPCSTR file, LPDIENUMEFFECTSINFILECALLBACK cb, LPVOID ref, DWORD f)
    {
        return inner_->EnumEffectsInFile(file, cb, ref, f);
    }
    virtual HRESULT STDMETHODCALLTYPE WriteEffectToFile(LPCSTR file, DWORD n, LPDIFILEEFFECT e, DWORD f)
    {
        return inner_->WriteEffectToFile(file, n, e, f);
    }

private:
    IDirectInputDevice8A* inner_;
    LONG refs_ = 1;
    char name_[MAX_PATH] = "?";
};

struct EnumContext
{
    LPDIENUMDEVICESCALLBACKA callback;
    LPVOID ref;
    int listed = 0, left = 0;
};

BOOL CALLBACK EnumDevice7(LPCDIDEVICEINSTANCEA inst, LPVOID p)
{
    auto* c = static_cast<EnumContext*>(p);
    DWORD t = Type7(inst->dwDevType);
    Log("input: device '%s' (type %08lx -> %s)", inst->tszInstanceName, inst->dwDevType,
        !t ? "not listed" : GET_DIDEVICE_TYPE(t) == kType7Joystick ? "joystick" : GET_DIDEVICE_TYPE(t) == kType7Mouse ? "mouse" : "keyboard");
    if (!t)
    {
        c->left++;
        return DIENUM_CONTINUE;
    }
    c->listed++;
    DIDEVICEINSTANCEA d = *inst;
    d.dwSize = sizeof d;
    d.dwDevType = t;
    return c->callback(&d, c->ref);
}

class Input7 final
{
public:
    explicit Input7(IDirectInput8A* inner) : inner_(inner) {}

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out)
    {
        if (!out) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, kIID_DirectInputA) || IsEqualIID(riid, kIID_DirectInput2A) ||
            IsEqualIID(riid, kIID_DirectInput7A))
        {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    virtual ULONG STDMETHODCALLTYPE AddRef() { return InterlockedIncrement(&refs_); }
    virtual ULONG STDMETHODCALLTYPE Release()
    {
        LONG r = InterlockedDecrement(&refs_);
        if (!r)
        {
            inner_->Release();
            delete this;
        }
        return r;
    }
    // IDirectInputA
    virtual HRESULT STDMETHODCALLTYPE CreateDevice(REFGUID guid, Device7** out, LPUNKNOWN outer)
    {
        if (!out) return DIERR_INVALIDPARAM;
        *out = nullptr;
        if (outer) return DIERR_NOAGGREGATION;
        IDirectInputDevice8A* d = nullptr;
        HRESULT hr = inner_->CreateDevice(guid, &d, nullptr);
        if (FAILED(hr)) return hr;
        *out = new Device7(d);
        return hr;
    }
    virtual HRESULT STDMETHODCALLTYPE EnumDevices(DWORD type, LPDIENUMDEVICESCALLBACKA cb, LPVOID ref, DWORD flags)
    {
        if (!cb) return DIERR_INVALIDPARAM;
        // The DirectInput 7 type filters (0, device, mouse, keyboard, joystick) have the numbers of
        // the DirectInput 8 classes (all, device, pointer, keyboard, game controller). Only devices
        // that are plugged in: the game opens every device of the list.
        EnumContext c{cb, ref};
        HRESULT hr = inner_->EnumDevices(type, &EnumDevice7, &c, flags | DIEDFL_ATTACHEDONLY);
        Log("input: device list (type %lu) through DirectInput 8: %d device(s) for the game, %d left out, hr %08lx", type, c.listed, c.left,
            static_cast<unsigned long>(hr));
        return hr;
    }
    virtual HRESULT STDMETHODCALLTYPE GetDeviceStatus(REFGUID guid) { return inner_->GetDeviceStatus(guid); }
    virtual HRESULT STDMETHODCALLTYPE RunControlPanel(HWND w, DWORD flags) { return inner_->RunControlPanel(w, flags); }
    virtual HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE, DWORD) { return DI_OK; }  // made by DirectInputCreateA
    // IDirectInput2A
    virtual HRESULT STDMETHODCALLTYPE FindDevice(REFGUID cls, LPCSTR name, LPGUID out) { return inner_->FindDevice(cls, name, out); }
    // IDirectInput7A
    virtual HRESULT STDMETHODCALLTYPE CreateDeviceEx(REFGUID guid, REFIID riid, LPVOID* out, LPUNKNOWN outer)
    {
        if (!out) return DIERR_INVALIDPARAM;
        *out = nullptr;
        Device7* d = nullptr;
        HRESULT hr = CreateDevice(guid, &d, outer);
        if (FAILED(hr)) return hr;
        hr = d->QueryInterface(riid, out);
        d->Release();
        return hr;
    }

private:
    IDirectInput8A* inner_;
    LONG refs_ = 1;
};

HRESULT WINAPI DirectInputCreateA7on8(HINSTANCE inst, DWORD version, void** out, LPUNKNOWN outer)
{
    if (out && !outer)
    {
        IDirectInput8A* di8 = nullptr;
        HRESULT hr = g_create8(inst, DIRECTINPUT_VERSION, IID_IDirectInput8A, reinterpret_cast<void**>(&di8), nullptr);
        if (SUCCEEDED(hr) && di8)
        {
            *out = new Input7(di8);
            static bool logged;
            if (!logged)
            {
                logged = true;
                Log("input: DirectInput %lx of the game on DirectInput 8", version);
            }
            return DI_OK;
        }
        Log("input: DirectInput8Create -> %08lx, Windows' DINPUT.dll instead", static_cast<unsigned long>(hr));
    }
    return g_legacyCreate(inst, version, out, outer);
}
}  // namespace

void InstallDirectInput8(HINSTANCE dll)
{
    char ini[MAX_PATH];
    DWORD n = GetModuleFileNameA(dll, ini, MAX_PATH);
    while (n > 0 && ini[n - 1] != '\\') n--;
    ini[n] = 0;
    strcat_s(ini, "steelblades.ini");
    if (!GetPrivateProfileIntA("input", "dinput8", 1, ini))
    {
        Log("input: Windows' DINPUT.dll (steelblades.ini dinput8=0)");
        return;
    }
    // From System32 only: a dinput8.dll in the game folder (mods, wrappers) is not ours to load.
    HMODULE m = LoadLibraryExA("dinput8.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (m) g_create8 = reinterpret_cast<Create8Fn>(GetProcAddress(m, "DirectInput8Create"));
    if (!g_create8)
    {
        Log("input: no dinput8.dll, Windows' DINPUT.dll");
        return;
    }
    void* original = nullptr;
    if (PatchGameImport("DINPUT.dll", "DirectInputCreateA", reinterpret_cast<void*>(&DirectInputCreateA7on8), &original))
        g_legacyCreate = reinterpret_cast<CreateFn>(original);
    else
        Log("input: DirectInputCreateA not found, DirectInput 8 not installed");
}
