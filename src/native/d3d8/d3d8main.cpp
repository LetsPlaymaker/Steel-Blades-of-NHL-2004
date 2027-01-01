// Steel Blades d3d8.dll: entry point, logging, format helpers and IDirect3D8.
#include "d3d8impl.h"
#include <cstdio>
#include <cstdarg>
#include <share.h>
#include <algorithm>

static FILE* g_log;
static std::mutex g_logLock;

void Log(const char* fmt, ...)
{
    if (!g_log) return;
    std::lock_guard<std::mutex> l(g_logLock);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

// ---------------------------------------------------------------- formats

bool IsDisplayFormat16(D3DFORMAT f)
{
    return f == D3DFMT_R5G6B5 || f == D3DFMT_X1R5G5B5 || f == D3DFMT_A1R5G5B5 || f == D3DFMT_A4R4G4B4
        || f == D3DFMT_A8R3G3B2 || f == D3DFMT_X4R4G4B4;
}

bool IsBlockCompressed(D3DFORMAT f)
{
    return f == D3DFMT_DXT1 || f == D3DFMT_DXT2 || f == D3DFMT_DXT3 || f == D3DFMT_DXT4 || f == D3DFMT_DXT5;
}

UINT FormatBits(D3DFORMAT f)
{
    switch (f)
    {
    case D3DFMT_R8G8B8: return 24;
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: case D3DFMT_A2B10G10R10: case D3DFMT_G16R16:
    case D3DFMT_X8L8V8U8: case D3DFMT_Q8W8V8U8: case D3DFMT_V16U16: case D3DFMT_A2W10V10U10:
    case D3DFMT_D32: case D3DFMT_D24S8: case D3DFMT_D24X8: case D3DFMT_D24X4S4: case D3DFMT_A8B8G8R8:
    case D3DFMT_X8B8G8R8: case D3DFMT_A2R10G10B10:
        return 32;
    case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4:
    case D3DFMT_A8R3G3B2: case D3DFMT_X4R4G4B4: case D3DFMT_A8P8: case D3DFMT_A8L8: case D3DFMT_V8U8:
    case D3DFMT_L6V5U5: case D3DFMT_D16: case D3DFMT_D16_LOCKABLE: case D3DFMT_D15S1:
    case D3DFMT_UYVY: case D3DFMT_YUY2: case D3DFMT_L16:
        return 16;
    case D3DFMT_R3G3B2: case D3DFMT_A8: case D3DFMT_P8: case D3DFMT_L8: case D3DFMT_A4L4:
        return 8;
    case D3DFMT_DXT1: return 4;
    case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5: return 8;
    default: return 32;
    }
}

UINT RowBytes(D3DFORMAT f, UINT w)
{
    if (IsBlockCompressed(f)) return ((w + 3) / 4) * (f == D3DFMT_DXT1 ? 8 : 16);
    return (w * FormatBits(f) + 7) / 8;
}

UINT Rows(D3DFORMAT f, UINT h) { return IsBlockCompressed(f) ? (h + 3) / 4 : h; }

UINT SurfaceBytes(D3DFORMAT f, UINT w, UINT h) { return RowBytes(f, w) * Rows(f, h); }

// ---------------------------------------------------------------- Direct3D8

Direct3D8::Direct3D8(IDirect3D9Ex* d3d9) : d3d9_(d3d9) {}
Direct3D8::~Direct3D8() { d3d9_->Release(); }

HRESULT __stdcall Direct3D8::QueryInterface(REFIID riid, void** obj)
{
    if (!obj) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDirect3D8)
    {
        *obj = this;
        AddRef();
        return S_OK;
    }
    *obj = nullptr;
    return E_NOINTERFACE;
}

ULONG __stdcall Direct3D8::AddRef() { return ++ref_; }

ULONG __stdcall Direct3D8::Release()
{
    LONG r = --ref_;
    if (r == 0) delete this;
    return r;
}

HRESULT __stdcall Direct3D8::RegisterSoftwareDevice(void* init) { return d3d9_->RegisterSoftwareDevice(init); }
UINT __stdcall Direct3D8::GetAdapterCount() { return d3d9_->GetAdapterCount(); }

HRESULT __stdcall Direct3D8::GetAdapterIdentifier(UINT adapter, DWORD, D3DADAPTER_IDENTIFIER8* id)
{
    if (!id) return D3DERR_INVALIDCALL;
    D3DADAPTER_IDENTIFIER9 id9 = {};
    HRESULT hr = d3d9_->GetAdapterIdentifier(adapter, 0, &id9);
    if (FAILED(hr)) return hr;
    memcpy(id->Driver, id9.Driver, sizeof(id->Driver));
    memcpy(id->Description, id9.Description, sizeof(id->Description));
    id->DriverVersion = id9.DriverVersion;
    id->VendorId = id9.VendorId;
    id->DeviceId = id9.DeviceId;
    id->SubSysId = id9.SubSysId;
    id->Revision = id9.Revision;
    id->DeviceIdentifier = id9.DeviceIdentifier;
    id->WHQLLevel = 1;
    return D3D_OK;
}

// The game only accepts 16-bit fullscreen modes. Every resolution the monitor offers is
// listed twice: as R5G6B5 (what the game asks for) and as X8R8G8B8. Rendering always uses
// 32 bit; the 16-bit modes are presented in a window (see ConvertPresentParameters).
void Direct3D8::BuildModes(UINT adapter)
{
    if (modesAdapter_ == adapter) return;
    modes_.clear();
    UINT n = d3d9_->GetAdapterModeCount(adapter, D3DFMT_X8R8G8B8);
    std::vector<D3DDISPLAYMODE> base;
    for (UINT i = 0; i < n; i++)
    {
        D3DDISPLAYMODE m;
        if (SUCCEEDED(d3d9_->EnumAdapterModes(adapter, D3DFMT_X8R8G8B8, i, &m))) base.push_back(m);
    }
    for (D3DFORMAT f : {D3DFMT_R5G6B5, D3DFMT_X8R8G8B8})
        for (D3DDISPLAYMODE m : base)
        {
            m.Format = f;
            modes_.push_back(m);
        }
    // The render size of matches must be selectable even if the monitor has no such mode.
    UINT gw, gh;
    DisplayGameResolution(&gw, &gh);
    bool listed = false;
    for (auto& m : base)
        if (m.Width == gw && m.Height == gh) listed = true;
    if (!listed && !base.empty())
        for (D3DFORMAT f : {D3DFMT_R5G6B5, D3DFMT_X8R8G8B8})
            modes_.push_back(D3DDISPLAYMODE{gw, gh, base.back().RefreshRate, f});
    modesAdapter_ = adapter;
    Log("display modes: %u (from %u desktop modes)", (unsigned)modes_.size(), n);
}

UINT __stdcall Direct3D8::GetAdapterModeCount(UINT adapter)
{
    BuildModes(adapter);
    return (UINT)modes_.size();
}

HRESULT __stdcall Direct3D8::EnumAdapterModes(UINT adapter, UINT mode, D3DDISPLAYMODE* m)
{
    BuildModes(adapter);
    if (!m || mode >= modes_.size()) return D3DERR_INVALIDCALL;
    *m = modes_[mode];
    return D3D_OK;
}

HRESULT __stdcall Direct3D8::GetAdapterDisplayMode(UINT adapter, D3DDISPLAYMODE* m)
{
    return d3d9_->GetAdapterDisplayMode(adapter, m);
}

static D3DFORMAT MapAdapterFormat(D3DFORMAT f)
{
    return (IsDisplayFormat16(f) || f == D3DFMT_UNKNOWN || f == D3DFMT_A8R8G8B8) ? D3DFMT_X8R8G8B8 : f;
}

HRESULT __stdcall Direct3D8::CheckDeviceType(UINT adapter, D3DDEVTYPE type, D3DFORMAT display, D3DFORMAT back, BOOL windowed)
{
    D3DFORMAT d = MapAdapterFormat(display);
    D3DFORMAT b = (IsDisplayFormat16(back) || back == D3DFMT_UNKNOWN) ? D3DFMT_X8R8G8B8 : back;
    if (!windowed && d != D3DFMT_X8R8G8B8) return D3DERR_NOTAVAILABLE;
    return d3d9_->CheckDeviceType(adapter, type, D3DFMT_X8R8G8B8, b, TRUE);
}

HRESULT __stdcall Direct3D8::CheckDeviceFormat(UINT adapter, D3DDEVTYPE type, D3DFORMAT adapterFmt, DWORD usage, D3DRESOURCETYPE rtype, D3DFORMAT fmt)
{
    HRESULT hr = d3d9_->CheckDeviceFormat(adapter, type, MapAdapterFormat(adapterFmt), usage, rtype, fmt);
    static int logged;
    if (logged < 200 && getenv("STEELBLADES_PROFILE") && atoi(getenv("STEELBLADES_PROFILE")) == 11)
    {
        logged++;
        Log("format check: adapter fmt %d (as %d) usage %lx type %d fmt %d -> %08lx", adapterFmt, MapAdapterFormat(adapterFmt), usage,
            rtype, fmt, hr);
    }
    return hr;
}

HRESULT __stdcall Direct3D8::CheckDeviceMultiSampleType(UINT adapter, D3DDEVTYPE type, D3DFORMAT fmt, BOOL, D3DMULTISAMPLE_TYPE ms)
{
    D3DFORMAT f = IsDisplayFormat16(fmt) ? D3DFMT_X8R8G8B8 : fmt;
    return d3d9_->CheckDeviceMultiSampleType(adapter, type, f, TRUE, ms, nullptr);
}

HRESULT __stdcall Direct3D8::CheckDepthStencilMatch(UINT adapter, D3DDEVTYPE type, D3DFORMAT adapterFmt, D3DFORMAT rtFmt, D3DFORMAT dsFmt)
{
    HRESULT hr = d3d9_->CheckDepthStencilMatch(adapter, type, MapAdapterFormat(adapterFmt), rtFmt, dsFmt);
    if (FAILED(hr) && IsDisplayFormat16(rtFmt))  // the back buffer really is 32 bit
        hr = d3d9_->CheckDepthStencilMatch(adapter, type, D3DFMT_X8R8G8B8, D3DFMT_X8R8G8B8, dsFmt);
    return hr;
}

void Direct3D8::ConvertCaps(const D3DCAPS9& in, void* caps8)
{
    D3DCAPS9 c = in;
    c.Caps2 |= 0x80000;                                   // D3DCAPS2_CANRENDERWINDOWED
    if (c.RasterCaps & D3DPRASTERCAPS_DEPTHBIAS) c.RasterCaps |= 0x4000;  // D3DPRASTERCAPS_ZBIAS
    c.DevCaps &= ~D3DDEVCAPS_PUREDEVICE;
    c.VertexShaderVersion = (std::min)(c.VertexShaderVersion, (DWORD)D3DVS_VERSION(1, 1));
    c.PixelShaderVersion = (std::min)(c.PixelShaderVersion, (DWORD)D3DPS_VERSION(1, 4));
    c.MaxVertexShaderConst = (std::min)(c.MaxVertexShaderConst, (DWORD)256);
    c.PresentationIntervals |= D3DPRESENT_INTERVAL_IMMEDIATE | D3DPRESENT_INTERVAL_ONE;
    memcpy(caps8, &c, D3DCAPS8_SIZE);
}

HRESULT __stdcall Direct3D8::GetDeviceCaps(UINT adapter, D3DDEVTYPE type, void* caps8)
{
    if (!caps8) return D3DERR_INVALIDCALL;
    D3DCAPS9 c9 = {};
    HRESULT hr = d3d9_->GetDeviceCaps(adapter, type, &c9);
    if (SUCCEEDED(hr)) ConvertCaps(c9, caps8);
    return hr;
}

HMONITOR __stdcall Direct3D8::GetAdapterMonitor(UINT adapter) { return d3d9_->GetAdapterMonitor(adapter); }

D3DPRESENT_PARAMETERS ConvertPresentParameters(const D3DPRESENT_PARAMETERS8& pp, D3DFORMAT desktopFormat, bool* fakeFullscreen)
{
    D3DPRESENT_PARAMETERS p = {};
    bool fake = !pp.Windowed;
    p.BackBufferWidth = pp.BackBufferWidth;
    p.BackBufferHeight = pp.BackBufferHeight;
    p.BackBufferFormat = (fake || IsDisplayFormat16(pp.BackBufferFormat)) ? D3DFMT_X8R8G8B8 : pp.BackBufferFormat;
    if (p.BackBufferFormat == D3DFMT_UNKNOWN) p.BackBufferFormat = desktopFormat;
    p.BackBufferCount = pp.BackBufferCount;
    p.MultiSampleType = pp.MultiSampleType;
    p.MultiSampleQuality = 0;
    switch (pp.SwapEffect)
    {
    case 2: p.SwapEffect = D3DSWAPEFFECT_FLIP; break;
    case 3: case 4: p.SwapEffect = D3DSWAPEFFECT_COPY; break;
    default: p.SwapEffect = D3DSWAPEFFECT_DISCARD; break;
    }
    p.hDeviceWindow = pp.hDeviceWindow;
    p.Windowed = TRUE;
    p.EnableAutoDepthStencil = pp.EnableAutoDepthStencil;
    p.AutoDepthStencilFormat = pp.AutoDepthStencilFormat;
    p.Flags = pp.Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    p.FullScreen_RefreshRateInHz = 0;
    if (fake)
        p.PresentationInterval = DisplayVsync() || pp.FullScreen_PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE
            ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
    else
        p.PresentationInterval = pp.SwapEffect == 4 ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
    if (fakeFullscreen) *fakeFullscreen = fake;
    return p;
}

// A "fullscreen" game gets a flip-model swap chain the size of its (borderless, monitor-sized)
// window; the game itself draws into a render target of the size it asked for, which Present
// scales into the swap chain (Device8::CreateGameTargets). Flip model lets Windows hand the
// window straight to the display ("independent flip"): latency and vsync as in exclusive
// fullscreen, variable refresh rate where available.
void ToFlipModel(D3DPRESENT_PARAMETERS& p, HWND window)
{
    RECT c = {};
    UINT mw, mh;
    if (DisplaySwapChainSize(window, &mw, &mh))
    {
        p.BackBufferWidth = mw;
        p.BackBufferHeight = mh;
    }
    else if (window && GetClientRect(window, &c) && c.right > 0 && c.bottom > 0)
    {
        p.BackBufferWidth = c.right;
        p.BackBufferHeight = c.bottom;
    }
    p.SwapEffect = D3DSWAPEFFECT_FLIPEX;
    p.BackBufferCount = 2;
    p.MultiSampleType = D3DMULTISAMPLE_NONE;
    p.MultiSampleQuality = 0;
    p.EnableAutoDepthStencil = FALSE;
    p.Flags = 0;
}

HRESULT __stdcall Direct3D8::CreateDevice(UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS8* pp, IDirect3DDevice8** device)
{
    if (!pp || !device) return D3DERR_INVALIDCALL;
    *device = nullptr;
    Log("CreateDevice(adapter %u, type %d, flags %lx): %ux%u fmt %d windowed %d depth %d/%d swap %lu interval %x",
        adapter, type, flags, pp->BackBufferWidth, pp->BackBufferHeight, pp->BackBufferFormat, pp->Windowed,
        pp->EnableAutoDepthStencil, pp->AutoDepthStencilFormat, pp->SwapEffect, pp->FullScreen_PresentationInterval);

    D3DDISPLAYMODE desk = {};
    d3d9_->GetAdapterDisplayMode(adapter, &desk);
    bool fake = false;
    D3DPRESENT_PARAMETERS p9 = ConvertPresentParameters(*pp, desk.Format, &fake);

    // Always hardware vertex processing: every current GPU runs vs 1.1 natively. A pure
    // device is never used because the wrapper reads state back.
    DWORD flags9 = (flags & ~(D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_MIXED_VERTEXPROCESSING | D3DCREATE_PUREDEVICE))
        | D3DCREATE_HARDWARE_VERTEXPROCESSING;
    if (fake) ToFlipModel(p9, pp->hDeviceWindow ? pp->hDeviceWindow : focus);
    IDirect3DDevice9Ex* dev9 = nullptr;
    HRESULT hr = d3d9_->CreateDeviceEx(adapter, type, focus, flags9, &p9, nullptr, &dev9);
    Log("CreateDeviceEx -> %08lx (swap chain %ux%u fmt %d, swap effect %d, interval %x)", hr, p9.BackBufferWidth,
        p9.BackBufferHeight, p9.BackBufferFormat, p9.SwapEffect, p9.PresentationInterval);
    if (FAILED(hr)) return hr;
    *device = new Device8(this, dev9, *pp, fake);
    return D3D_OK;
}

// ---------------------------------------------------------------- exports

extern "C" IDirect3D8* __stdcall Direct3DCreate8(UINT sdk)
{
    IDirect3D9Ex* d3d9 = nullptr;
    HRESULT hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d9);
    Log("Direct3DCreate8(%u): Direct3DCreate9Ex -> %08lx", sdk, hr);
    return SUCCEEDED(hr) ? new Direct3D8(d3d9) : nullptr;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(inst);
        char path[MAX_PATH];
        DWORD n = GetModuleFileNameA(inst, path, MAX_PATH);
        while (n > 0 && path[n - 1] != '\\') n--;
        path[n] = 0;
        // A second test instance (STEELBLADES_INSTANCE=2, network tests on one PC) logs separately.
        char instance[8] = {};
        GetEnvironmentVariableA("STEELBLADES_INSTANCE", instance, sizeof instance);
        char folder[MAX_PATH];
        strcpy_s(folder, path);
        strcat_s(path, instance[0] && strcmp(instance, "1") != 0 ? "steelblades-d3d8-2.log" : "steelblades-d3d8.log");
        // Test runs (steelblades probe always sets STEELBLADES_MUTE) would overwrite the log of the
        // player's last real session: that one is moved to steelblades-d3d8-player.log first.
        char mute[8] = {};
        bool test = GetEnvironmentVariableA("STEELBLADES_MUTE", mute, sizeof mute) > 0;
        if (test)
        {
            FILE* old = nullptr;
            char first[128] = {};
            if (fopen_s(&old, path, "r") == 0 && old)
            {
                if (!fgets(first, sizeof first, old)) first[0] = 0;
                fclose(old);
            }
            if (strstr(first, "player session"))
            {
                strcat_s(folder, "steelblades-d3d8-player.log");
                MoveFileExA(path, folder, MOVEFILE_REPLACE_EXISTING);
            }
        }
        g_log = _fsopen(path, "w", _SH_DENYWR);
        Log("Steel Blades d3d8 (Direct3D 8 on Direct3D 9Ex), %s", test ? "test run" : "player session");
        LogEnvironment();
        InstallCrashLog();
        InstallTestMute();
        InstallSoundLog();  // after InstallTestMute: wraps its DirectSoundCreate hook
        InstallHdFiles();  // before InstallFileTrace: the trace wraps its CreateFileA hook
        InstallFileTrace();
        InstallPbpTrace();
        InstallPortraitTrace();
        InstallSeasonYear();  // before InstallUserData: saves of another start year are moved aside
        InstallUserData();
        InstallGdiTrace();
        InstallTestInstance();
        InstallNet();
        InstallDirectInput8(inst);  // first: gamepad and autokey wrap its DirectInputCreateA
        InstallGamepad(inst);  // before InstallAutoKey: both wrap DirectInputCreateA
        InstallAutoKey();
        InstallScriptLifetime();
        InstallScriptErrorLog();
        InstallTextCodePage();
        InstallFrontendTools(inst);
        InstallRegistryGuard(inst);
        InstallDisplay(inst);
        InstallFrameTools(inst);
        InstallGamePatches();
        InstallJerseySlots();
        InstallTiming();
        InstallStallSampler();
    }
    else if (reason == DLL_PROCESS_DETACH && g_log)
    {
        fclose(g_log);
        g_log = nullptr;
    }
    return TRUE;
}
