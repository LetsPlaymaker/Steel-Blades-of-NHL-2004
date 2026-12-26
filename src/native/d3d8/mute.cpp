// Steel Blades d3d8.dll: silent test runs.
// STEELBLADES_MUTE=1 mutes this process's audio session on every active output device before
// the game makes its first sound, so invisible tests are inaudible too (the player may be
// wearing a headset). The volume mixer setting belongs to this process only and ends with it.
#include "d3d8impl.h"
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <vector>

namespace
{
HANDLE g_muted;  // signalled once the first mute pass is done
std::vector<ISimpleAudioVolume*> g_volumes;  // kept alive so the session and its mute persist

using DirectSoundCreateFn = HRESULT(WINAPI*)(const GUID*, void**, IUnknown*);
DirectSoundCreateFn g_directSoundCreate;

// The game's first sound comes through DirectSoundCreate: it waits until the session is muted.
HRESULT WINAPI HookDirectSoundCreate(const GUID* device, void** ds, IUnknown* outer)
{
    DWORD w = WaitForSingleObject(g_muted, 10000);
    Log("mute: DirectSoundCreate after mute (%s)", w == WAIT_OBJECT_0 ? "confirmed" : "TIMEOUT");
    if (w != WAIT_OBJECT_0) return E_FAIL;  // better no sound than sound in a test
    return g_directSoundCreate(device, ds, outer);
}

int MuteAllDevices(UINT* active = nullptr)
{
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&en))))
        return 0;
    int muted = 0;
    IMMDeviceCollection* devices = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices)))
    {
        UINT count = 0;
        devices->GetCount(&count);
        if (active) *active = count;
        for (UINT i = 0; i < count; i++)
        {
            IMMDevice* dev = nullptr;
            if (FAILED(devices->Item(i, &dev))) continue;
            IAudioSessionManager* mgr = nullptr;
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&mgr))))
            {
                ISimpleAudioVolume* vol = nullptr;
                // GUID_NULL + not cross-process: the default session of this process, which
                // DirectSound and DirectShow use.
                if (SUCCEEDED(mgr->GetSimpleAudioVolume(&GUID_NULL, FALSE, &vol)))
                {
                    BOOL isMuted = FALSE;
                    vol->GetMute(&isMuted);
                    if (!isMuted && g_muted && WaitForSingleObject(g_muted, 0) == WAIT_OBJECT_0)
                        Log("mute: session was unmuted again, muting");
                    if (SUCCEEDED(vol->SetMute(TRUE, nullptr))) muted++;
                    bool kept = false;
                    for (auto* v : g_volumes)
                        if (v == vol) kept = true;
                    if (kept) vol->Release();
                    else g_volumes.push_back(vol);
                }
                mgr->Release();
            }
            dev->Release();
        }
        devices->Release();
    }
    en->Release();
    return muted;
}

DWORD WINAPI MuteThread(LPVOID)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // Release DirectSound only when every active output device has the session muted.
    for (int attempt = 0;; attempt++)
    {
        UINT active = UINT_MAX;
        int muted = MuteAllDevices(&active);
        if (active != UINT_MAX && static_cast<UINT>(muted) == active)
        {
            Log("mute: test run, audio session muted on %d of %u output device(s)", muted, active);
            SetEvent(g_muted);
            break;
        }
        if (attempt % 20 == 0) Log("mute: not confirmed yet (%d muted, %d active), sound stays blocked", muted, active == UINT_MAX ? -1 : (int)active);
        Sleep(50);
    }
    // Devices that appear later (e.g. a headset plugged in during the test) get muted as well.
    for (;;)
    {
        Sleep(250);
        MuteAllDevices();
    }
}
}  // namespace

// Returns true when muting was requested; the caller then waits for the first pass.
bool InstallTestMute()
{
    char value[8];
    if (!GetEnvironmentVariableA("STEELBLADES_MUTE", value, sizeof value) || value[0] != '1') return false;
    g_muted = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (!PatchGameImport("DSOUND.dll", "#1", reinterpret_cast<void*>(&HookDirectSoundCreate),
                         reinterpret_cast<void**>(&g_directSoundCreate)))
        Log("mute: DirectSoundCreate import not found");
    CloseHandle(CreateThread(nullptr, 0, MuteThread, nullptr, 0, nullptr));
    return true;
}
