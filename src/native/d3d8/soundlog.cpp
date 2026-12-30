// Steel Blades d3d8.dll: sound diagnostics in the log ("sound:"). The game plays everything
// through DirectSound (DSOUND ordinal 1). Logged: the default output device, DirectSoundCreate,
// the cooperative level, the primary buffer format, the first buffers and plays, every failure,
// and every 30 s how many sounds were started. Nothing is changed.
#include "d3d8impl.h"
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <dsound.h>
#include <algorithm>

namespace
{
using DirectSoundCreateFn = HRESULT(WINAPI*)(const GUID*, void**, IUnknown*);
using CreateBufferFn = HRESULT(STDMETHODCALLTYPE*)(IDirectSound*, LPCDSBUFFERDESC, LPDIRECTSOUNDBUFFER*, LPUNKNOWN);
using CoopFn = HRESULT(STDMETHODCALLTYPE*)(IDirectSound*, HWND, DWORD);
using PlayFn = HRESULT(STDMETHODCALLTYPE*)(IDirectSoundBuffer*, DWORD, DWORD, DWORD);
using SetFormatFn = HRESULT(STDMETHODCALLTYPE*)(IDirectSoundBuffer*, LPCWAVEFORMATEX);
using SetVolumeFn = HRESULT(STDMETHODCALLTYPE*)(IDirectSoundBuffer*, LONG);

DirectSoundCreateFn g_create;
CreateBufferFn g_createBuffer;
CoopFn g_coop;
PlayFn g_play;
SetFormatFn g_setFormat;
SetVolumeFn g_setVolume;
using PositionFn = HRESULT(STDMETHODCALLTYPE*)(IDirectSoundBuffer*, LPDWORD, LPDWORD);
PositionFn g_position;
bool g_warpSound;  // STEELBLADES_TIMEWARP=dsound (tests only): play positions advance at double speed

// Test only: the reported play position runs twice as fast as the real one (one streaming buffer).
HRESULT STDMETHODCALLTYPE HookPosition(IDirectSoundBuffer* b, LPDWORD play, LPDWORD write)
{
    DWORD p = 0, w = 0;
    HRESULT hr = g_position(b, &p, &w);
    static IDirectSoundBuffer* s_buffer;
    static DWORD s_size, s_last, s_fake;
    if (SUCCEEDED(hr))
    {
        if (b != s_buffer)
        {
            DSBCAPS caps{sizeof caps};
            b->GetCaps(&caps);
            s_buffer = b;
            s_size = caps.dwBufferBytes ? caps.dwBufferBytes : 1;
            s_last = s_fake = p;
        }
        DWORD delta = (p + s_size - s_last) % s_size;
        s_last = p;
        s_fake = (s_fake + 2 * delta) % s_size;
        DWORD lead = (w + s_size - p) % s_size;
        p = s_fake & ~3u;
        w = (p + lead) % s_size;
    }
    if (play) *play = p;
    if (write) *write = w;
    return hr;
}
// Test only (STEELBLADES_CAPTURE_AUDIO=<file>): every block the game writes into a sound buffer, appended to
// <file> as [u32 buffer number][u32 Hz][u16 channels][u16 bits][u32 bytes][u32 tick count][data]. A muted test can then show
// that a sound was played (tools\scripts\audio_capture.py finds a clip in it).
using UnlockFn = HRESULT(STDMETHODCALLTYPE*)(IDirectSoundBuffer*, LPVOID, DWORD, LPVOID, DWORD);
UnlockFn g_unlock;
FILE* g_capture;
std::mutex g_captureLock;
struct CapturedBuffer
{
    IDirectSoundBuffer* buffer;
    DWORD number, rate;
    WORD channels, bits;
};
std::vector<CapturedBuffer> g_captured;

void CaptureWrite(const CapturedBuffer& b, const void* data, DWORD bytes)
{
    if (!data || !bytes) return;
    fwrite(&b.number, 4, 1, g_capture);
    fwrite(&b.rate, 4, 1, g_capture);
    fwrite(&b.channels, 2, 1, g_capture);
    fwrite(&b.bits, 2, 1, g_capture);
    fwrite(&bytes, 4, 1, g_capture);
    DWORD tick = GetTickCount();
    fwrite(&tick, 4, 1, g_capture);
    fwrite(data, 1, bytes, g_capture);
}

HRESULT STDMETHODCALLTYPE HookUnlock(IDirectSoundBuffer* b, LPVOID p1, DWORD n1, LPVOID p2, DWORD n2)
{
    {
        std::lock_guard<std::mutex> lock(g_captureLock);
        for (const auto& c : g_captured)
            if (c.buffer == b)
            {
                CaptureWrite(c, p1, n1);
                CaptureWrite(c, p2, n2);
                break;
            }
    }
    return g_unlock(b, p1, n1, p2, n2);
}

std::atomic<LONG> g_buffers, g_plays, g_failures;
std::atomic<DWORD> g_lastSummary;

void Patch(void* object, int slot, void* hook, void** original)
{
    void** vtable = *static_cast<void***>(object);
    if (vtable[slot] == hook) return;
    DWORD old;
    VirtualProtect(&vtable[slot], sizeof(void*), PAGE_READWRITE, &old);
    *original = vtable[slot];
    vtable[slot] = hook;
    VirtualProtect(&vtable[slot], sizeof(void*), old, &old);
}

void Summary()
{
    DWORD now = GetTickCount();
    DWORD last = g_lastSummary;
    if (now - last < 30000 || !g_lastSummary.compare_exchange_strong(last, now)) return;
    Log("sound: %ld buffers, %ld plays, %ld failures so far", g_buffers.load(), g_plays.load(), g_failures.load());
}

HRESULT STDMETHODCALLTYPE HookPlay(IDirectSoundBuffer* b, DWORD r1, DWORD prio, DWORD flags)
{
    HRESULT hr = g_play(b, r1, prio, flags);
    LONG n = ++g_plays;
    if (FAILED(hr))
    {
        if (++g_failures <= 20) Log("sound: Play(flags %lx) -> %08lx", flags, hr);
    }
    else if (n <= 3)
        Log("sound: Play #%ld (flags %lx) ok", n, flags);
    Summary();
    return hr;
}

HRESULT STDMETHODCALLTYPE HookSetFormat(IDirectSoundBuffer* b, LPCWAVEFORMATEX f)
{
    HRESULT hr = g_setFormat(b, f);
    if (f)
        Log("sound: primary format %lu Hz, %u ch, %u bit -> %08lx", f->nSamplesPerSec, f->nChannels, f->wBitsPerSample, hr);
    return hr;
}

HRESULT STDMETHODCALLTYPE HookSetVolume(IDirectSoundBuffer* b, LONG v)
{
    HRESULT hr = g_setVolume(b, v);
    if (FAILED(hr) && ++g_failures <= 20) Log("sound: SetVolume(%ld) -> %08lx", v, hr);
    return hr;
}

bool SeenFlags(DWORD flags)  // true the first time a combination of buffer flags appears
{
    static std::mutex m;
    static std::vector<DWORD> seen;
    std::lock_guard<std::mutex> lock(m);
    if (std::find(seen.begin(), seen.end(), flags) != seen.end()) return false;
    seen.push_back(flags);
    return true;
}

HRESULT STDMETHODCALLTYPE HookCreateBuffer(IDirectSound* ds, LPCDSBUFFERDESC d, LPDIRECTSOUNDBUFFER* out, LPUNKNOWN outer)
{
    HRESULT hr = g_createBuffer(ds, d, out, outer);
    LONG n = ++g_buffers;
    bool primary = d && (d->dwFlags & DSBCAPS_PRIMARYBUFFER);
    if (FAILED(hr))
    {
        if (++g_failures <= 20)
            Log("sound: CreateSoundBuffer(flags %lx, %lu bytes%s) -> %08lx", d ? d->dwFlags : 0, d ? d->dwBufferBytes : 0,
                primary ? ", primary" : "", hr);
    }
    else if (primary || n <= 3 || SeenFlags(d ? d->dwFlags : 0))
    {
        const WAVEFORMATEX* f = d ? d->lpwfxFormat : nullptr;
        Log("sound: buffer #%ld%s flags %lx, %lu bytes, %lu Hz %u ch %u bit", n, primary ? " (primary)" : "", d ? d->dwFlags : 0,
            d ? d->dwBufferBytes : 0, f ? f->nSamplesPerSec : 0, f ? f->nChannels : 0, f ? f->wBitsPerSample : 0);
    }
    if (SUCCEEDED(hr) && out && *out)
    {
        Patch(*out, 12, reinterpret_cast<void*>(&HookPlay), reinterpret_cast<void**>(&g_play));
        Patch(*out, 14, reinterpret_cast<void*>(&HookSetFormat), reinterpret_cast<void**>(&g_setFormat));
        Patch(*out, 15, reinterpret_cast<void*>(&HookSetVolume), reinterpret_cast<void**>(&g_setVolume));
        if (g_warpSound && !primary) Patch(*out, 4, reinterpret_cast<void*>(&HookPosition), reinterpret_cast<void**>(&g_position));
        if (g_capture && !primary && d && d->lpwfxFormat)
        {
            std::lock_guard<std::mutex> lock(g_captureLock);
            g_captured.push_back({*out, static_cast<DWORD>(n), d->lpwfxFormat->nSamplesPerSec, d->lpwfxFormat->nChannels,
                                  d->lpwfxFormat->wBitsPerSample});
            Patch(*out, 19, reinterpret_cast<void*>(&HookUnlock), reinterpret_cast<void**>(&g_unlock));
        }
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE HookCoop(IDirectSound* ds, HWND hwnd, DWORD level)
{
    HRESULT hr = g_coop(ds, hwnd, level);
    char cls[64] = {}, title[64] = {};
    GetClassNameA(hwnd, cls, sizeof cls);
    GetWindowTextA(hwnd, title, sizeof title);
    Log("sound: SetCooperativeLevel(window %p '%s' class %s, visible %d, level %lu) -> %08lx", hwnd, title, cls,
        IsWindowVisible(hwnd) ? 1 : 0, level, hr);
    return hr;
}

void LogDefaultDevice()
{
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&en))))
    {
        Log("sound: no audio device enumerator");
        return;
    }
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)))
    {
        IPropertyStore* props = nullptr;
        PROPVARIANT name;
        PropVariantInit(&name);
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &name)) &&
            name.vt == VT_LPWSTR)
            Log("sound: default output '%ls'", name.pwszVal);
        PropVariantClear(&name);
        if (props) props->Release();
        dev->Release();
    }
    else
        Log("sound: no default output device");
    en->Release();
}

// Windows remembers volume and mute per program path and output device (volume mixer). A
// silent test run mutes this program's session; a normal run puts it back to audible, and logs
// what it found on every output device.
void CheckSessions()
{
    char value[8];
    bool testMute = GetEnvironmentVariableA("STEELBLADES_MUTE", value, sizeof value) && value[0] == '1';
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&en))))
        return;
    IMMDeviceCollection* devices = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices)))
    {
        UINT count = 0;
        devices->GetCount(&count);
        for (UINT i = 0; i < count; i++)
        {
            IMMDevice* dev = nullptr;
            if (FAILED(devices->Item(i, &dev))) continue;
            wchar_t name[128] = L"?";
            IPropertyStore* props = nullptr;
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &pv)) &&
                pv.vt == VT_LPWSTR)
                lstrcpynW(name, pv.pwszVal, 128);
            PropVariantClear(&pv);
            if (props) props->Release();
            IAudioSessionManager* mgr = nullptr;
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&mgr))))
            {
                ISimpleAudioVolume* vol = nullptr;
                if (SUCCEEDED(mgr->GetSimpleAudioVolume(&GUID_NULL, FALSE, &vol)))
                {
                    BOOL muted = FALSE;
                    float level = 1.0f;
                    vol->GetMute(&muted);
                    vol->GetMasterVolume(&level);
                    Log("sound: output '%ls': game volume %d%%%s", name, static_cast<int>(level * 100 + 0.5f), muted ? ", muted" : "");
                    if (!testMute)
                    {
                        if (muted && SUCCEEDED(vol->SetMute(FALSE, nullptr))) Log("sound: '%ls' unmuted (left over from a test run)", name);
                        if (level < 0.05f && SUCCEEDED(vol->SetMasterVolume(1.0f, nullptr))) Log("sound: '%ls' game volume back to 100%%", name);
                    }
                    vol->Release();
                }
                mgr->Release();
            }
            dev->Release();
        }
        devices->Release();
    }
    en->Release();
}

HRESULT WINAPI HookDirectSoundCreate(const GUID* device, void** out, IUnknown* outer)
{
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    LogDefaultDevice();
    HRESULT hr = g_create(device, out, outer);
    static bool checked;
    if (!checked)  // after the create: then the session exists
    {
        checked = true;
        CheckSessions();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    Log("sound: DirectSoundCreate(%s) -> %08lx", device ? "chosen device" : "default device", hr);
    if (SUCCEEDED(hr) && out && *out)
    {
        Patch(*out, 3, reinterpret_cast<void*>(&HookCreateBuffer), reinterpret_cast<void**>(&g_createBuffer));
        Patch(*out, 6, reinterpret_cast<void*>(&HookCoop), reinterpret_cast<void**>(&g_coop));
    }
    return hr;
}
}  // namespace

void InstallSoundLog()
{
    char warp[8] = {};
    g_warpSound = GetEnvironmentVariableA("STEELBLADES_TIMEWARP", warp, sizeof warp) && !strcmp(warp, "dsound");
    char capture[MAX_PATH];
    if (GetEnvironmentVariableA("STEELBLADES_CAPTURE_AUDIO", capture, MAX_PATH) && fopen_s(&g_capture, capture, "wb") == 0)
        Log("sound: capturing every buffer write to %s (test)", capture);
    void* original = nullptr;
    if (PatchGameImport("DSOUND.dll", "#1", reinterpret_cast<void*>(&HookDirectSoundCreate), &original))
        g_create = reinterpret_cast<DirectSoundCreateFn>(original);
    else
        Log("sound: DirectSoundCreate import not found");
}
