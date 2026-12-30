// Steel Blades d3d8.dll: IDirect3DDevice8 on IDirect3DDevice9Ex.
#include "d3d8impl.h"
#include <intrin.h>
#include <vector>

namespace
{
IDirect3DSurface9* S9(IDirect3DSurface8* s) { return s ? static_cast<Surface8*>(s)->D9() : nullptr; }
IDirect3DVertexBuffer9* VB9(IDirect3DVertexBuffer8* b) { return b ? static_cast<VertexBuffer8*>(b)->D9() : nullptr; }
IDirect3DIndexBuffer9* IB9(IDirect3DIndexBuffer8* b) { return b ? static_cast<IndexBuffer8*>(b)->D9() : nullptr; }

template <class T>
void Replace(T*& slot, T* value)
{
    if (value) value->AddRef();
    if (slot) slot->Release();
    slot = value;
}

// Direct3D 8 render states removed in Direct3D 9
constexpr DWORD RS_LINEPATTERN = 10, RS_ZVISIBLE = 30, RS_EDGEANTIALIAS = 40, RS_ZBIAS = 47,
                RS_SOFTWAREVERTEXPROCESSING = 153, RS_PATCHSEGMENTS = 164;

// Direct3D 8 texture stage states that became sampler states in Direct3D 9
D3DSAMPLERSTATETYPE SamplerStateOf(DWORD tss)
{
    switch (tss)
    {
    case 13: return D3DSAMP_ADDRESSU;
    case 14: return D3DSAMP_ADDRESSV;
    case 15: return D3DSAMP_BORDERCOLOR;
    case 16: return D3DSAMP_MAGFILTER;
    case 17: return D3DSAMP_MINFILTER;
    case 18: return D3DSAMP_MIPFILTER;
    case 19: return D3DSAMP_MIPMAPLODBIAS;
    case 20: return D3DSAMP_MAXMIPLEVEL;
    case 21: return D3DSAMP_MAXANISOTROPY;
    case 25: return D3DSAMP_ADDRESSW;
    default: return (D3DSAMPLERSTATETYPE)0;
    }
}

constexpr DWORD kShaderHandleBit = 0x80000000;  // FVF codes never use it in practice
}  // namespace

Device8::Device8(Direct3D8* d3d, IDirect3DDevice9Ex* dev9, const D3DPRESENT_PARAMETERS8& requested, bool fakeFullscreen)
    : d3d_(d3d), dev9_(dev9), fakeFullscreen_(fakeFullscreen)
{
    d3d_->AddRef();
    ApplyFakeFullscreen(requested);
    if (fakeFullscreen_) CreateGameTargets(requested);
}

HRESULT Device8::CreateGameTargets(const D3DPRESENT_PARAMETERS8& pp)
{
    ReleaseGameTargets();
    UINT w = pp.BackBufferWidth, h = pp.BackBufferHeight;
    D3DMULTISAMPLE_TYPE ms = static_cast<D3DMULTISAMPLE_TYPE>(pp.MultiSampleType);
    if (ms == D3DMULTISAMPLE_NONE)
        ms = GfxMultisample(dev9_, pp.EnableAutoDepthStencil ? static_cast<D3DFORMAT>(pp.AutoDepthStencilFormat) : D3DFMT_UNKNOWN,
                            (pp.Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER) != 0);
    HRESULT hr = dev9_->CreateRenderTarget(w, h, D3DFMT_X8R8G8B8, ms, 0, (pp.Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER) != 0,
                                           &gameTarget_, nullptr);
    if (SUCCEEDED(hr) && pp.EnableAutoDepthStencil)
        hr = dev9_->CreateDepthStencilSurface(w, h, static_cast<D3DFORMAT>(pp.AutoDepthStencilFormat), ms, 0, TRUE, &gameDepth_, nullptr);
    if (SUCCEEDED(hr)) hr = dev9_->SetRenderTarget(0, gameTarget_);
    if (SUCCEEDED(hr)) hr = dev9_->SetDepthStencilSurface(gameDepth_);
    Log("game targets %ux%u (multisample %d, depth fmt %d) -> %08lx", w, h, ms, pp.EnableAutoDepthStencil ? pp.AutoDepthStencilFormat : 0, hr);
    DisplaySetGameTarget(SUCCEEDED(hr) ? w : 0, SUCCEEDED(hr) ? h : 0);
    return hr;
}

void Device8::ReleaseGameTargets()
{
    if (gameTarget_ || gameDepth_)
    {
        // detach them first: the swap chain's own buffer is the only one always valid
        IDirect3DSurface9* bb = nullptr;
        if (SUCCEEDED(dev9_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)))
        {
            dev9_->SetRenderTarget(0, bb);
            bb->Release();
        }
        dev9_->SetDepthStencilSurface(nullptr);
    }
    if (gameTarget_) gameTarget_->Release();
    if (gameDepth_) gameDepth_->Release();
    gameTarget_ = gameDepth_ = nullptr;
}

Device8::~Device8()
{
    // The flip-model swap chain's last frame stays on the window after the device is gone, and GDI paints
    // under it: when the game left a match and drew its 4:3 menu, the bars beside it kept the match (player
    // report 28.12.2026). A black frame is the last one shown.
    if (gameTarget_)
    {
        IDirect3DSurface9* bb = nullptr;
        if (SUCCEEDED(dev9_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)))
        {
            dev9_->ColorFill(bb, nullptr, D3DCOLOR_XRGB(0, 0, 0));
            bb->Release();
            HRESULT hr = dev9_->PresentEx(nullptr, nullptr, nullptr, nullptr, 0);
            Log("device: black frame before release -> %08lx", hr);
        }
    }
    ReleaseGameTargets();
    for (auto*& t : textures_) Replace<IDirect3DBaseTexture8>(t, nullptr);
    for (auto*& s : streams_) Replace<IDirect3DVertexBuffer8>(s, nullptr);
    Replace<IDirect3DIndexBuffer8>(indices_, nullptr);
    for (auto& kv : vertexShaders_)
    {
        if (kv.second->decl9) kv.second->decl9->Release();
        if (kv.second->vs9) kv.second->vs9->Release();
        delete kv.second;
    }
    for (auto& kv : pixelShaders_)
    {
        if (kv.second->ps9) kv.second->ps9->Release();
        delete kv.second;
    }
    OverlayDeviceGone(dev9_);
    GfxDeviceGone(dev9_);
    LoadScreenDeviceGone(dev9_);
    FightDeviceGone(dev9_);
    ScoreClockDeviceGone(dev9_);
    DisplaySetGameTarget(0, 0);
    ULONG left = dev9_->Release();
    Log("device: released (Direct3D 9 references left %lu)", left);
    d3d_->Release();
}

void Device8::ApplyFakeFullscreen(const D3DPRESENT_PARAMETERS8& pp)
{
    presentWindow_ = pp.hDeviceWindow;
    if (!presentWindow_)
    {
        D3DDEVICE_CREATION_PARAMETERS cp = {};
        dev9_->GetCreationParameters(&cp);
        presentWindow_ = cp.hFocusWindow;
    }
    fakeFullscreen_ = !pp.Windowed;
    if (!fakeFullscreen_) return;
    fakeMode_.Width = pp.BackBufferWidth;
    fakeMode_.Height = pp.BackBufferHeight;
    fakeMode_.RefreshRate = pp.FullScreen_RefreshRateInHz ? pp.FullScreen_RefreshRateInHz : 60;
    fakeMode_.Format = pp.BackBufferFormat == D3DFMT_UNKNOWN ? D3DFMT_R5G6B5 : pp.BackBufferFormat;
}

HRESULT __stdcall Device8::QueryInterface(REFIID riid, void** obj)
{
    if (!obj) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDirect3DDevice8)
    {
        *obj = this;
        AddRef();
        return S_OK;
    }
    *obj = nullptr;
    return E_NOINTERFACE;
}

ULONG __stdcall Device8::AddRef() { return ++ref_; }

ULONG __stdcall Device8::Release()
{
    ULONG r = --ref_;
    if (r == 0) delete this;
    return r;
}

HRESULT __stdcall Device8::TestCooperativeLevel()
{
    HRESULT hr = dev9_->TestCooperativeLevel();
    return (hr == S_PRESENT_OCCLUDED || hr == S_PRESENT_MODE_CHANGED) ? D3D_OK : hr;
}

UINT __stdcall Device8::GetAvailableTextureMem() { return dev9_->GetAvailableTextureMem(); }
HRESULT __stdcall Device8::ResourceManagerDiscardBytes(DWORD) { return dev9_->EvictManagedResources(); }

HRESULT __stdcall Device8::GetDirect3D(IDirect3D8** d3d)
{
    if (!d3d) return D3DERR_INVALIDCALL;
    *d3d = d3d_;
    d3d_->AddRef();
    return D3D_OK;
}

HRESULT __stdcall Device8::GetDeviceCaps(void* caps8)
{
    if (!caps8) return D3DERR_INVALIDCALL;
    D3DCAPS9 c9 = {};
    HRESULT hr = dev9_->GetDeviceCaps(&c9);
    if (SUCCEEDED(hr)) Direct3D8::ConvertCaps(c9, caps8);
    return hr;
}

HRESULT __stdcall Device8::GetDisplayMode(D3DDISPLAYMODE* mode)
{
    if (!mode) return D3DERR_INVALIDCALL;
    if (fakeFullscreen_)
    {
        *mode = fakeMode_;
        return D3D_OK;
    }
    return dev9_->GetDisplayMode(0, mode);
}

HRESULT __stdcall Device8::GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* p) { return dev9_->GetCreationParameters(p); }
HRESULT __stdcall Device8::SetCursorProperties(UINT x, UINT y, IDirect3DSurface8* bmp) { return dev9_->SetCursorProperties(x, y, S9(bmp)); }
void __stdcall Device8::SetCursorPosition(UINT x, UINT y, DWORD flags) { dev9_->SetCursorPosition((int)x, (int)y, flags); }
BOOL __stdcall Device8::ShowCursor(BOOL show) { return dev9_->ShowCursor(show); }

HRESULT __stdcall Device8::CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS8* pp, IDirect3DSwapChain8** sc)
{
    if (!pp || !sc) return D3DERR_INVALIDCALL;
    D3DDISPLAYMODE desk = {};
    dev9_->GetDisplayMode(0, &desk);
    D3DPRESENT_PARAMETERS p9 = ConvertPresentParameters(*pp, desk.Format, nullptr);
    IDirect3DSwapChain9* sc9 = nullptr;
    HRESULT hr = dev9_->CreateAdditionalSwapChain(&p9, &sc9);
    *sc = SUCCEEDED(hr) ? new SwapChain8(this, sc9) : nullptr;
    LOG_FAIL(hr, "CreateAdditionalSwapChain");
    return hr;
}

HRESULT __stdcall Device8::Reset(D3DPRESENT_PARAMETERS8* pp)
{
    if (!pp) return D3DERR_INVALIDCALL;
    D3DDISPLAYMODE desk = {};
    dev9_->GetDisplayMode(0, &desk);
    bool fake = false;
    D3DPRESENT_PARAMETERS p9 = ConvertPresentParameters(*pp, desk.Format, &fake);
    ReleaseGameTargets();
    if (fake) ToFlipModel(p9, pp->hDeviceWindow ? pp->hDeviceWindow : presentWindow_);
    HRESULT hr = dev9_->ResetEx(&p9, nullptr);
    Log("Reset %ux%u windowed %d -> %08lx", pp->BackBufferWidth, pp->BackBufferHeight, pp->Windowed, hr);
    if (SUCCEEDED(hr))
    {
        ApplyFakeFullscreen(*pp);
        if (fakeFullscreen_) CreateGameTargets(*pp);
        // Reset returns the device to its default state.
        for (auto*& t : textures_) Replace<IDirect3DBaseTexture8>(t, nullptr);
        for (auto*& s : streams_) Replace<IDirect3DVertexBuffer8>(s, nullptr);
        Replace<IDirect3DIndexBuffer8>(indices_, nullptr);
        baseVertexIndex_ = 0;
        hudApplied_ = -1;
        orthoActive_ = false;
        vertexShader_ = 0;
        pixelShader_ = 0;
    }
    return hr;
}

static int g_labelShot;  // STEELBLADES_PROFILE=10: save the picture after this label

HRESULT __stdcall Device8::Present(const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty)
{
    static LONG presents = 0;
    GfxSceneEffects(dev9_, gameTarget_);  // colour style: under the HUD and the overlays
    LoadScreenOverlay(dev9_);
    OverlayDraw(dev9_);
    CameraFrame();
    FrameCameraSample(cameraTaken_ && cameraHash_ != lastCameraHash_);
    lastCameraHash_ = cameraHash_;
    cameraTaken_ = false;
    if (diagSkip_ != 0x7FFFFFFF && diagSkip_ != diagCaptured_)
    {
        // second half of a skip phase: save what is left without that shader
        static DWORD phaseStart = 0;
        static int phaseId = 0x7FFFFFFF;
        if (phaseId != diagSkip_)
        {
            phaseId = diagSkip_;
            phaseStart = GetTickCount();
        }
        else if (GetTickCount() - phaseStart > 1500)
        {
            char name[64];
            static int shot = 0;
            if (diagSkip_ >= 0) sprintf_s(name, "skip-%02d-vs%03d.bmp", shot++, diagSkip_);
            else sprintf_s(name, "skip-fvf%x.bmp", -diagSkip_);
            CaptureFrameTo(dev9_, name);
            diagCaptured_ = diagSkip_;
        }
    }
    HRESULT hr;
    if (gameTarget_)
    {
        // The game's frame goes undistorted into the centre of the monitor-sized swap chain.
        IDirect3DSurface9* bb = nullptr;
        if (SUCCEEDED(dev9_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)))
        {
            D3DSURFACE_DESC bd;
            bb->GetDesc(&bd);
            RECT fit = {0, 0, (LONG)bd.Width, (LONG)bd.Height};
            DisplayKeepFilled(presentWindow_);
            DisplayPresentRect(bd.Width, bd.Height, fakeMode_.Width, fakeMode_.Height, &fit);
            if (fit.left > 0 || fit.top > 0) dev9_->ColorFill(bb, nullptr, D3DCOLOR_XRGB(0, 0, 0));
            HRESULT sr = GfxPresent(dev9_, gameTarget_, bb, fit);
            if (sr == S_FALSE) sr = dev9_->StretchRect(gameTarget_, nullptr, bb, &fit, D3DTEXF_LINEAR);
            LOG_FAIL(sr, "present StretchRect");
            bb->Release();
        }
        if (const char* turnShot = CameraShotDue()) CaptureFrameTo(dev9_, turnShot);
        if (g_labelShot)
        {
            char name[32];
            sprintf_s(name, "label-%d.bmp", g_labelShot);
            g_labelShot = 0;
            CaptureFrameTo(dev9_, name);
        }
        FrameStatsBeforePresent(dev9_);
        PerfScope timing(TimePresent);
        DisplayPaceFrame();
        hr = dev9_->PresentEx(nullptr, nullptr, nullptr, nullptr, 0);
    }
    else
    {
        FrameStatsBeforePresent(dev9_);
        PerfScope timing(TimePresent);
        DisplayPaceFrame();
        hr = dev9_->PresentEx(src, dst, wnd, dirty, 0);
    }
    FrameStatsAfterPresent();
    LONG n = InterlockedIncrement(&presents);
    if (n <= 3 || (n & (n - 1)) == 0) Log("Present #%ld -> %08lx", n, hr);
    return (hr == S_PRESENT_OCCLUDED || hr == S_PRESENT_MODE_CHANGED) ? D3D_OK : hr;
}

HRESULT __stdcall Device8::GetBackBuffer(UINT index, D3DBACKBUFFER_TYPE type, IDirect3DSurface8** surface)
{
    if (!surface) return D3DERR_INVALIDCALL;
    if (gameTarget_)
    {
        if (index != 0)
        {
            *surface = nullptr;
            return D3DERR_INVALIDCALL;
        }
        gameTarget_->AddRef();
        *surface = Surface8::Wrap(this, gameTarget_);
        return D3D_OK;
    }
    IDirect3DSurface9* s9 = nullptr;
    HRESULT hr = dev9_->GetBackBuffer(0, index, type, &s9);
    *surface = SUCCEEDED(hr) ? Surface8::Wrap(this, s9) : nullptr;
    return hr;
}

HRESULT __stdcall Device8::GetRasterStatus(D3DRASTER_STATUS* s) { return dev9_->GetRasterStatus(0, s); }
void __stdcall Device8::SetGammaRamp(DWORD flags, const D3DGAMMARAMP* ramp) { dev9_->SetGammaRamp(0, flags, ramp); }
void __stdcall Device8::GetGammaRamp(D3DGAMMARAMP* ramp) { dev9_->GetGammaRamp(0, ramp); }

// ---------------------------------------------------------------- resources

HRESULT __stdcall Device8::CreateTexture(UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DTexture8** tex)
{
    PerfCount(PerfCreateTexture);
    if (getenv("STEELBLADES_PROFILE") && atoi(getenv("STEELBLADES_PROFILE")) == 11 && w >= 512 && (fmt == D3DFMT_A1R5G5B5 || fmt == D3DFMT_R5G6B5 || fmt == D3DFMT_A8R8G8B8))
    {
        Log("big16: CreateTexture %ux%u levels %u usage %lx fmt %d pool %d from %p", w, h, levels, usage, fmt, pool, _ReturnAddress());
    }
    if (!tex) return D3DERR_INVALIDCALL;
    *tex = nullptr;
    DWORD usage9 = usage & ~D3DUSAGE_SOFTWAREPROCESSING;
    IDirect3DTexture9 *gpu = nullptr, *shadow = nullptr;
    HRESULT hr = dev9_->CreateTexture(w, h, levels, usage9, fmt, pool == D3DPOOL_MANAGED ? D3DPOOL_DEFAULT : pool, &gpu, nullptr);
    if (SUCCEEDED(hr) && pool == D3DPOOL_MANAGED)
    {
        hr = dev9_->CreateTexture(w, h, gpu->GetLevelCount(), 0, fmt, D3DPOOL_SYSTEMMEM, &shadow, nullptr);
        if (FAILED(hr)) gpu->Release();
    }
    if (FAILED(hr))
    {
        Log("CreateTexture %ux%u levels %u usage %lx fmt %d pool %d -> %08lx", w, h, levels, usage, fmt, pool, hr);
        return hr;
    }
    *tex = new Texture8(this, gpu, shadow, pool, usage);
    return D3D_OK;
}

HRESULT __stdcall Device8::CreateVolumeTexture(UINT w, UINT h, UINT d, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DVolumeTexture8** tex)
{
    PerfCount(PerfCreateTexture);
    if (!tex) return D3DERR_INVALIDCALL;
    *tex = nullptr;
    DWORD usage9 = usage & ~D3DUSAGE_SOFTWAREPROCESSING;
    IDirect3DVolumeTexture9 *gpu = nullptr, *shadow = nullptr;
    HRESULT hr = dev9_->CreateVolumeTexture(w, h, d, levels, usage9, fmt, pool == D3DPOOL_MANAGED ? D3DPOOL_DEFAULT : pool, &gpu, nullptr);
    if (SUCCEEDED(hr) && pool == D3DPOOL_MANAGED)
    {
        hr = dev9_->CreateVolumeTexture(w, h, d, gpu->GetLevelCount(), 0, fmt, D3DPOOL_SYSTEMMEM, &shadow, nullptr);
        if (FAILED(hr)) gpu->Release();
    }
    if (FAILED(hr))
    {
        Log("CreateVolumeTexture %ux%ux%u fmt %d pool %d -> %08lx", w, h, d, fmt, pool, hr);
        return hr;
    }
    *tex = new VolumeTexture8(this, gpu, shadow, pool, usage);
    return D3D_OK;
}

HRESULT __stdcall Device8::CreateCubeTexture(UINT edge, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DCubeTexture8** tex)
{
    PerfCount(PerfCreateTexture);
    if (!tex) return D3DERR_INVALIDCALL;
    *tex = nullptr;
    DWORD usage9 = usage & ~D3DUSAGE_SOFTWAREPROCESSING;
    IDirect3DCubeTexture9 *gpu = nullptr, *shadow = nullptr;
    HRESULT hr = dev9_->CreateCubeTexture(edge, levels, usage9, fmt, pool == D3DPOOL_MANAGED ? D3DPOOL_DEFAULT : pool, &gpu, nullptr);
    if (SUCCEEDED(hr) && pool == D3DPOOL_MANAGED)
    {
        hr = dev9_->CreateCubeTexture(edge, gpu->GetLevelCount(), 0, fmt, D3DPOOL_SYSTEMMEM, &shadow, nullptr);
        if (FAILED(hr)) gpu->Release();
    }
    if (FAILED(hr))
    {
        Log("CreateCubeTexture %u fmt %d pool %d -> %08lx", edge, fmt, pool, hr);
        return hr;
    }
    *tex = new CubeTexture8(this, gpu, shadow, pool, usage);
    return D3D_OK;
}

HRESULT __stdcall Device8::CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer8** vb)
{
    PerfCount(PerfCreateBuffer);
    if (!vb) return D3DERR_INVALIDCALL;
    IDirect3DVertexBuffer9* b9 = nullptr;
    HRESULT hr = dev9_->CreateVertexBuffer(length, usage & ~D3DUSAGE_SOFTWAREPROCESSING, fvf,
                                           pool == D3DPOOL_MANAGED ? D3DPOOL_DEFAULT : pool, &b9, nullptr);
    *vb = SUCCEEDED(hr) ? new VertexBuffer8(this, b9, pool, usage) : nullptr;
    if (FAILED(hr)) Log("CreateVertexBuffer %u usage %lx fvf %lx pool %d -> %08lx", length, usage, fvf, pool, hr);
    return hr;
}

HRESULT __stdcall Device8::CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DIndexBuffer8** ib)
{
    PerfCount(PerfCreateBuffer);
    if (!ib) return D3DERR_INVALIDCALL;
    IDirect3DIndexBuffer9* b9 = nullptr;
    HRESULT hr = dev9_->CreateIndexBuffer(length, usage & ~D3DUSAGE_SOFTWAREPROCESSING, fmt,
                                          pool == D3DPOOL_MANAGED ? D3DPOOL_DEFAULT : pool, &b9, nullptr);
    *ib = SUCCEEDED(hr) ? new IndexBuffer8(this, b9, pool, usage) : nullptr;
    if (FAILED(hr)) Log("CreateIndexBuffer %u usage %lx fmt %d pool %d -> %08lx", length, usage, fmt, pool, hr);
    return hr;
}

HRESULT __stdcall Device8::CreateRenderTarget(UINT w, UINT h, D3DFORMAT fmt, D3DMULTISAMPLE_TYPE ms, BOOL lockable, IDirect3DSurface8** s)
{
    if (!s) return D3DERR_INVALIDCALL;
    IDirect3DSurface9* s9 = nullptr;
    HRESULT hr = dev9_->CreateRenderTarget(w, h, fmt, ms, 0, lockable, &s9, nullptr);
    *s = SUCCEEDED(hr) ? Surface8::Wrap(this, s9) : nullptr;
    LOG_FAIL(hr, "CreateRenderTarget");
    return hr;
}

HRESULT __stdcall Device8::CreateDepthStencilSurface(UINT w, UINT h, D3DFORMAT fmt, D3DMULTISAMPLE_TYPE ms, IDirect3DSurface8** s)
{
    if (!s) return D3DERR_INVALIDCALL;
    IDirect3DSurface9* s9 = nullptr;
    HRESULT hr = dev9_->CreateDepthStencilSurface(w, h, fmt, ms, 0, FALSE, &s9, nullptr);
    *s = SUCCEEDED(hr) ? Surface8::Wrap(this, s9) : nullptr;
    LOG_FAIL(hr, "CreateDepthStencilSurface");
    return hr;
}

HRESULT __stdcall Device8::CreateImageSurface(UINT w, UINT h, D3DFORMAT fmt, IDirect3DSurface8** s)
{
    if (!s) return D3DERR_INVALIDCALL;
    IDirect3DSurface9* s9 = nullptr;
    HRESULT hr = dev9_->CreateOffscreenPlainSurface(w, h, fmt, D3DPOOL_SYSTEMMEM, &s9, nullptr);
    *s = SUCCEEDED(hr) ? Surface8::Wrap(this, s9) : nullptr;
    if (FAILED(hr)) Log("CreateImageSurface %ux%u fmt %d -> %08lx", w, h, fmt, hr);
    return hr;
}

static HRESULT CopyByLocking(IDirect3DSurface9* src, const RECT& r, IDirect3DSurface9* dst, POINT p, D3DFORMAT fmt)
{
    RECT dr = {p.x, p.y, p.x + (r.right - r.left), p.y + (r.bottom - r.top)};
    D3DLOCKED_RECT sl, dl;
    HRESULT hr = src->LockRect(&sl, &r, D3DLOCK_READONLY);
    if (FAILED(hr)) return hr;
    hr = dst->LockRect(&dl, &dr, 0);
    if (FAILED(hr))
    {
        src->UnlockRect();
        return hr;
    }
    UINT row = RowBytes(fmt, r.right - r.left), rows = Rows(fmt, r.bottom - r.top);
    for (UINT y = 0; y < rows; y++)
        memcpy(static_cast<BYTE*>(dl.pBits) + y * dl.Pitch, static_cast<const BYTE*>(sl.pBits) + y * sl.Pitch, row);
    dst->UnlockRect();
    src->UnlockRect();
    return D3D_OK;
}

HRESULT __stdcall Device8::CopyRects(IDirect3DSurface8* src, const RECT* srcRects, UINT count, IDirect3DSurface8* dst, const POINT* dstPoints)
{
    if (!src || !dst) return D3DERR_INVALIDCALL;
    IDirect3DSurface9 *s9 = S9(src), *d9 = S9(dst);
    D3DSURFACE_DESC sd, dd;
    s9->GetDesc(&sd);
    d9->GetDesc(&dd);
    if (getenv("STEELBLADES_PROFILE") && atoi(getenv("STEELBLADES_PROFILE")) == 11 && dd.Width >= 512)
        Log("big16: CopyRects %ux%u fmt %d pool %d -> %ux%u fmt %d pool %d, %u rects", sd.Width, sd.Height, sd.Format, sd.Pool,
            dd.Width, dd.Height, dd.Format, dd.Pool, count);
    if (sd.Format != dd.Format) return D3DERR_INVALIDCALL;  // Direct3D 8 does not convert either

    RECT whole = {0, 0, (LONG)sd.Width, (LONG)sd.Height};
    if (count == 0 || !srcRects)
    {
        count = 1;
        srcRects = &whole;
    }
    IDirect3DSurface9* resolved = nullptr;  // a multisampled source (anti-aliased frame) is resolved first
    if (sd.MultiSampleType != D3DMULTISAMPLE_NONE &&
        SUCCEEDED(dev9_->CreateRenderTarget(sd.Width, sd.Height, sd.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &resolved, nullptr)))
    {
        if (SUCCEEDED(dev9_->StretchRect(s9, nullptr, resolved, nullptr, D3DTEXF_NONE)))
        {
            s9 = resolved;
            sd.MultiSampleType = D3DMULTISAMPLE_NONE;
        }
    }
    HRESULT result = D3D_OK;
    for (UINT i = 0; i < count; i++)
    {
        const RECT& r = srcRects[i];
        POINT p = dstPoints ? dstPoints[i] : POINT{r.left, r.top};
        HRESULT hr;
        if (sd.Pool != D3DPOOL_DEFAULT && dd.Pool == D3DPOOL_DEFAULT)
        {
            hr = dev9_->UpdateSurface(s9, &r, d9, &p);
        }
        else if (sd.Pool == D3DPOOL_DEFAULT && dd.Pool == D3DPOOL_DEFAULT)
        {
            RECT dr = {p.x, p.y, p.x + (r.right - r.left), p.y + (r.bottom - r.top)};
            hr = dev9_->StretchRect(s9, &r, d9, &dr, D3DTEXF_NONE);
        }
        else if (sd.Pool == D3DPOOL_DEFAULT)
        {
            // Read back from video memory: whole render target into a system copy first.
            IDirect3DSurface9* tmp = nullptr;
            hr = dev9_->CreateOffscreenPlainSurface(sd.Width, sd.Height, sd.Format, D3DPOOL_SYSTEMMEM, &tmp, nullptr);
            if (SUCCEEDED(hr)) hr = dev9_->GetRenderTargetData(s9, tmp);
            if (SUCCEEDED(hr)) hr = CopyByLocking(tmp, r, d9, p, sd.Format);
            if (tmp) tmp->Release();
        }
        else
        {
            hr = CopyByLocking(s9, r, d9, p, sd.Format);
        }
        if (FAILED(hr))
        {
            Log("CopyRects pools %d->%d fmt %d -> %08lx", sd.Pool, dd.Pool, sd.Format, hr);
            result = hr;
        }
    }
    if (resolved) resolved->Release();
    if (auto* owner = static_cast<Surface8*>(dst)->Container()) MarkTextureDirty(owner);
    return result;
}

HRESULT __stdcall Device8::UpdateTexture(IDirect3DBaseTexture8* src, IDirect3DBaseTexture8* dst)
{
    HRESULT hr = dev9_->UpdateTexture(CpuTexture(src), GpuTexture(dst));
    LOG_FAIL(hr, "UpdateTexture");
    if (getenv("STEELBLADES_PROFILE") && atoi(getenv("STEELBLADES_PROFILE")) == 11) Log("big16: UpdateTexture %p -> %p", src, dst);
    return hr;
}

HRESULT __stdcall Device8::GetFrontBuffer(IDirect3DSurface8* dest) { return dev9_->GetFrontBufferData(0, S9(dest)); }

HRESULT __stdcall Device8::SetRenderTarget(IDirect3DSurface8* rt, IDirect3DSurface8* ds)
{
    HRESULT hr = D3D_OK;
    if (rt) hr = dev9_->SetRenderTarget(0, S9(rt));
    if (SUCCEEDED(hr)) hr = dev9_->SetDepthStencilSurface(S9(ds));
    LOG_FAIL(hr, "SetRenderTarget");
    return hr;
}

HRESULT __stdcall Device8::GetRenderTarget(IDirect3DSurface8** rt)
{
    if (!rt) return D3DERR_INVALIDCALL;
    IDirect3DSurface9* s9 = nullptr;
    HRESULT hr = dev9_->GetRenderTarget(0, &s9);
    *rt = SUCCEEDED(hr) ? Surface8::Wrap(this, s9) : nullptr;
    return hr;
}

HRESULT __stdcall Device8::GetDepthStencilSurface(IDirect3DSurface8** ds)
{
    if (!ds) return D3DERR_INVALIDCALL;
    IDirect3DSurface9* s9 = nullptr;
    HRESULT hr = dev9_->GetDepthStencilSurface(&s9);
    *ds = SUCCEEDED(hr) ? Surface8::Wrap(this, s9) : nullptr;
    return hr;
}

// ---------------------------------------------------------------- scene and fixed-function state

HRESULT __stdcall Device8::BeginScene() { return dev9_->BeginScene(); }
HRESULT __stdcall Device8::EndScene() { return dev9_->EndScene(); }
HRESULT __stdcall Device8::Clear(DWORD c, const D3DRECT* r, DWORD f, D3DCOLOR col, float z, DWORD s) { return dev9_->Clear(c, r, f, col, z, s); }
namespace
{
// STEELBLADES_PROFILE=5: game return addresses of a call, for locating the caller.
void LogCallers(const char* what, const void* frame)
{
    const DWORD* sp = static_cast<const DWORD*>(frame);
    char line[512];
    sprintf_s(line, "%s from:", what);
    for (int i = 0, found = 0; i < 400 && found < 10; i++)
    {
        DWORD v = sp[i];
        if (v < 0x401000 || v > 0x6F0000) continue;
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(reinterpret_cast<void*>(static_cast<UINT_PTR>(v)), &mbi, sizeof mbi) || !(mbi.Protect & 0xF0)) continue;
        char part[16];
        sprintf_s(part, " %08lx", v);
        strcat_s(line, part);
        found++;
    }
    Log("%s", line);
}
bool ProfileMode(int mode)
{
    static int value = -1;
    if (value < 0)
    {
        char v[8] = {};
        value = GetEnvironmentVariableA("STEELBLADES_PROFILE", v, sizeof v) ? atoi(v) : 0;
    }
    return value == mode;
}
}  // namespace

HRESULT __stdcall Device8::SetTransform(D3DTRANSFORMSTATETYPE t, const D3DMATRIX* m)
{
    if (ProfileMode(5) && t == D3DTS_PROJECTION && m)
    {
        static int n = 0;
        if (n++ < 6)
        {
            Log("projection: %.4g %.4g %.4g %.4g / %.4g %.4g %.4g %.4g / %.4g %.4g %.4g %.4g / %.4g %.4g %.4g %.4g", m->_11, m->_12,
                m->_13, m->_14, m->_21, m->_22, m->_23, m->_24, m->_31, m->_32, m->_33, m->_34, m->_41, m->_42, m->_43, m->_44);
            LogCallers("projection", _AddressOfReturnAddress());
        }
    }
    // The HUD and other 2D parts are drawn with an orthographic projection over the whole picture.
    // On a wide picture they keep their 4:3 proportions in the centre.
    if (t == D3DTS_WORLD && m)
        worldIdentity_ = m->_11 == 1 && m->_22 == 1 && m->_12 == 0 && m->_21 == 0 && m->_41 == 0 && m->_42 == 0;
    if (t == D3DTS_PROJECTION && m)
    {
        orthoActive_ = m->_34 == 0 && m->_44 == 1;
        gameProjection_ = *m;
        hudApplied_ = -1;
        if (orthoActive_ && DisplayAspect() > 1.34) return ApplyHudProjection(1);
    }
    return dev9_->SetTransform(t, m);
}
HRESULT __stdcall Device8::GetTransform(D3DTRANSFORMSTATETYPE t, D3DMATRIX* m)
{
    if (t == D3DTS_PROJECTION && m && hudApplied_ >= 0)
    {
        *m = gameProjection_;  // the game sees its own matrix, not the widescreen-adjusted one
        return D3D_OK;
    }
    return dev9_->GetTransform(t, m);
}
HRESULT __stdcall Device8::MultiplyTransform(D3DTRANSFORMSTATETYPE t, const D3DMATRIX* m) { return dev9_->MultiplyTransform(t, m); }
HRESULT __stdcall Device8::SetViewport(const D3DVIEWPORT9* vp) { return dev9_->SetViewport(vp); }
HRESULT __stdcall Device8::GetViewport(D3DVIEWPORT9* vp) { return dev9_->GetViewport(vp); }
HRESULT __stdcall Device8::SetMaterial(const D3DMATERIAL9* m) { return dev9_->SetMaterial(m); }
HRESULT __stdcall Device8::GetMaterial(D3DMATERIAL9* m) { return dev9_->GetMaterial(m); }
HRESULT __stdcall Device8::SetLight(DWORD i, const D3DLIGHT9* l) { return dev9_->SetLight(i, l); }
HRESULT __stdcall Device8::GetLight(DWORD i, D3DLIGHT9* l) { return dev9_->GetLight(i, l); }
HRESULT __stdcall Device8::LightEnable(DWORD i, BOOL e) { return dev9_->LightEnable(i, e); }
HRESULT __stdcall Device8::GetLightEnable(DWORD i, BOOL* e) { return dev9_->GetLightEnable(i, e); }
HRESULT __stdcall Device8::SetClipPlane(DWORD i, const float* p) { return dev9_->SetClipPlane(i, p); }
HRESULT __stdcall Device8::GetClipPlane(DWORD i, float* p) { return dev9_->GetClipPlane(i, p); }

HRESULT __stdcall Device8::SetRenderState(D3DRENDERSTATETYPE state, DWORD value)
{
    switch ((DWORD)state)
    {
    case RS_LINEPATTERN: linePattern_ = value; return D3D_OK;
    case RS_ZVISIBLE: zVisible_ = value; return D3D_OK;
    case RS_EDGEANTIALIAS:
        edgeAntialias_ = value;
        return dev9_->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, value);
    case RS_ZBIAS: {
        zBias_ = value;
        float bias = static_cast<float>(value) * -0.000005f;
        return dev9_->SetRenderState(D3DRS_DEPTHBIAS, *reinterpret_cast<DWORD*>(&bias));
    }
    case RS_SOFTWAREVERTEXPROCESSING: softwareVP_ = value; return D3D_OK;
    case RS_PATCHSEGMENTS: patchSegments_ = value; return D3D_OK;
    default: return dev9_->SetRenderState(state, value);
    }
}

HRESULT __stdcall Device8::GetRenderState(D3DRENDERSTATETYPE state, DWORD* value)
{
    if (!value) return D3DERR_INVALIDCALL;
    switch ((DWORD)state)
    {
    case RS_LINEPATTERN: *value = linePattern_; return D3D_OK;
    case RS_ZVISIBLE: *value = zVisible_; return D3D_OK;
    case RS_EDGEANTIALIAS: *value = edgeAntialias_; return D3D_OK;
    case RS_ZBIAS: *value = zBias_; return D3D_OK;
    case RS_SOFTWAREVERTEXPROCESSING: *value = softwareVP_; return D3D_OK;
    case RS_PATCHSEGMENTS: *value = patchSegments_; return D3D_OK;
    default: return dev9_->GetRenderState(state, value);
    }
}

// State blocks: Direct3D 8 hands out DWORD tokens; on 32-bit the Direct3D 9 pointer fits.
HRESULT __stdcall Device8::BeginStateBlock() { return dev9_->BeginStateBlock(); }

HRESULT __stdcall Device8::EndStateBlock(DWORD* token)
{
    if (!token) return D3DERR_INVALIDCALL;
    IDirect3DStateBlock9* sb = nullptr;
    HRESULT hr = dev9_->EndStateBlock(&sb);
    *token = static_cast<DWORD>(reinterpret_cast<UINT_PTR>(sb));
    return hr;
}

HRESULT __stdcall Device8::ApplyStateBlock(DWORD token)
{
    return token ? reinterpret_cast<IDirect3DStateBlock9*>(static_cast<UINT_PTR>(token))->Apply() : D3DERR_INVALIDCALL;
}

HRESULT __stdcall Device8::CaptureStateBlock(DWORD token)
{
    return token ? reinterpret_cast<IDirect3DStateBlock9*>(static_cast<UINT_PTR>(token))->Capture() : D3DERR_INVALIDCALL;
}

HRESULT __stdcall Device8::DeleteStateBlock(DWORD token)
{
    if (!token) return D3DERR_INVALIDCALL;
    reinterpret_cast<IDirect3DStateBlock9*>(static_cast<UINT_PTR>(token))->Release();
    return D3D_OK;
}

HRESULT __stdcall Device8::CreateStateBlock(D3DSTATEBLOCKTYPE type, DWORD* token)
{
    if (!token) return D3DERR_INVALIDCALL;
    IDirect3DStateBlock9* sb = nullptr;
    HRESULT hr = dev9_->CreateStateBlock(type, &sb);
    *token = static_cast<DWORD>(reinterpret_cast<UINT_PTR>(sb));
    return hr;
}

HRESULT __stdcall Device8::SetClipStatus(const D3DCLIPSTATUS9* s) { return dev9_->SetClipStatus(s); }
HRESULT __stdcall Device8::GetClipStatus(D3DCLIPSTATUS9* s) { return dev9_->GetClipStatus(s); }

HRESULT __stdcall Device8::GetTexture(DWORD stage, IDirect3DBaseTexture8** tex)
{
    if (!tex || stage >= 8) return D3DERR_INVALIDCALL;
    *tex = textures_[stage];
    if (*tex) (*tex)->AddRef();
    return D3D_OK;
}

HRESULT __stdcall Device8::SetTexture(DWORD stage, IDirect3DBaseTexture8* tex)
{
    if (stage >= 8) return D3DERR_INVALIDCALL;
    Replace(textures_[stage], tex);
    return dev9_->SetTexture(stage, GpuTexture(tex));
}

HRESULT __stdcall Device8::GetTextureStageState(DWORD stage, DWORD type, DWORD* value)
{
    if (D3DSAMPLERSTATETYPE s = SamplerStateOf(type)) return dev9_->GetSamplerState(stage, s, value);
    return dev9_->GetTextureStageState(stage, (D3DTEXTURESTAGESTATETYPE)type, value);
}

HRESULT __stdcall Device8::SetTextureStageState(DWORD stage, DWORD type, DWORD value)
{
    if (D3DSAMPLERSTATETYPE s = SamplerStateOf(type))
    {
        // D3DTEXF_FLATCUBIC (4) and D3DTEXF_GAUSSIANCUBIC (5) do not exist any more.
        if ((s == D3DSAMP_MAGFILTER || s == D3DSAMP_MINFILTER || s == D3DSAMP_MIPFILTER) && (value == 4 || value == 5))
            value = D3DTEXF_LINEAR;
        GfxSamplerState(dev9_, stage, s, value);
        return dev9_->SetSamplerState(stage, s, value);
    }
    return dev9_->SetTextureStageState(stage, (D3DTEXTURESTAGESTATETYPE)type, value);
}

HRESULT __stdcall Device8::ValidateDevice(DWORD* passes) { return dev9_->ValidateDevice(passes); }
HRESULT __stdcall Device8::GetInfo(DWORD, void*, DWORD) { return E_FAIL; }
HRESULT __stdcall Device8::SetPaletteEntries(UINT p, const PALETTEENTRY* e) { return dev9_->SetPaletteEntries(p, e); }
HRESULT __stdcall Device8::GetPaletteEntries(UINT p, PALETTEENTRY* e) { return dev9_->GetPaletteEntries(p, e); }
HRESULT __stdcall Device8::SetCurrentTexturePalette(UINT p) { return dev9_->SetCurrentTexturePalette(p); }
HRESULT __stdcall Device8::GetCurrentTexturePalette(UINT* p) { return dev9_->GetCurrentTexturePalette(p); }

// ---------------------------------------------------------------- drawing

// The HUD and other 2D parts are drawn with an orthographic projection over the whole picture.
// On a wide picture HUD elements keep their 4:3 proportions inside the centred 4:3 area, while
// elements spanning the whole original width (fades, the cinematic bars) still span the screen.

HRESULT Device8::ApplyHudProjection(int mode)
{
    if (hudApplied_ == mode) return D3D_OK;
    hudApplied_ = mode;
    D3DMATRIX p = gameProjection_;
    if (mode)
    {
        float k = static_cast<float>((4.0 / 3.0) / DisplayAspect());
        p._11 *= k;
        p._21 *= k;
        p._31 *= k;
        p._41 *= k;
        // a corner overlay: from the edge of the centred 4:3 area to the edge of the picture
        if (mode == 2) p._41 -= 1 - k;
        if (mode == 3) p._41 += 1 - k;
    }
    return dev9_->SetTransform(D3DTS_PROJECTION, &p);
}

// Match overlays in the top corners (NHL 2004's score clock, LINE 3, the EA Trax song, the other
// notices) sit at the picture's edges on a wide picture, as the scoreboards of NHL 2005/06/07 do
// (player feedback 28.12.2026), instead of at the edges of the centred 4:3 area. The element's box in
// clip space of the game's own 4:3 layout (x, y -1..1, y up): wholly in the upper 35 % and wholly in the
// left or right half -> 2 (left) or 3 (right); else 1 (centred). Not in menus or the pause menu. FEng's
// elements come with an identity world matrix; arena light sprites (drawn with the same kind of projection
// but placed by their world matrix) stay where they are.
int Device8::HudCorner(float minX, float maxX, float minY, float maxY) const
{
    // STEELBLADES_CORNERLOG=1: every distinct 2D element in a match (box rounded to 0.05), up to 400
    static int log = -1;
    if (log < 0) log = GetEnvironmentVariableA("STEELBLADES_CORNERLOG", nullptr, 0) ? 400 : 0;
    if (log > 0 && CameraInMatch())
    {
        static std::vector<long long> seen;
        long long key = (static_cast<long long>(minX * 20) & 0xFFFF) | (static_cast<long long>(maxX * 20) & 0xFFFF) << 16 |
                        (static_cast<long long>(minY * 20) & 0xFFFF) << 32 | (static_cast<long long>(maxY * 20) & 0xFFFF) << 48;
        if (std::find(seen.begin(), seen.end(), key) == seen.end())
        {
            seen.push_back(key);
            log--;
            Log("corner: fvf %lx box x %.2f..%.2f y %.2f..%.2f world %d", vertexShader_, minX, maxX, minY, maxY, worldIdentity_ ? 1 : 0);
        }
    }
    if (!CameraInMatch() || CameraPaused() || maxY < minY) return 1;
    // inside the picture (the clock's stick graphic reaches above it); 3D effects may come with a 2D-like projection
    if (minX < -1.05f || maxX > 1.05f || maxY > 1.4f || minY < 0.3f) return 1;
    if (maxX < 0.0f) return 2;
    if (minX > 0.0f) return 3;
    return 1;
}

// Diagnostics (STEELBLADES_PAUSEDRAWLOG=1): in the pause menu, every 2D draw of one frame every
// 1.5 s, with place, vertex alpha and blending (to find the elements of a menu).
static void LogPauseDraw(IDirect3DDevice9Ex* dev, DWORD vs, const void* data, UINT stride, UINT count)
{
    static int on = -1;
    if (on < 0) on = GetEnvironmentVariableA("STEELBLADES_PAUSEDRAWLOG", nullptr, 0) ? 1 : 0;
    if (!on || !CameraPaused() || !data || stride < 16) return;
    static DWORD windowStart, lastWindow;
    static int lines;
    DWORD now = GetTickCount();
    if (now - lastWindow >= 1500)
    {
        lastWindow = windowStart = now;
        Log("pause draws: ---");
    }
    if (now - windowStart > 12 || lines > 3000) return;
    lines++;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    int minA = 256, maxA = -1;
    UINT colour = (vs & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW ? 16 : 12;
    for (UINT i = 0; i < count; i++)
    {
        const BYTE* v = static_cast<const BYTE*>(data) + i * stride;
        const float* f = reinterpret_cast<const float*>(v);
        minX = (std::min)(minX, f[0]); maxX = (std::max)(maxX, f[0]);
        minY = (std::min)(minY, f[1]); maxY = (std::max)(maxY, f[1]);
        if ((vs & D3DFVF_DIFFUSE) && stride >= colour + 4)
        {
            int a = v[colour + 3];
            minA = (std::min)(minA, a); maxA = (std::max)(maxA, a);
        }
    }
    DWORD blend = 0, src = 0, dst = 0, cop = 0, aop = 0, a1 = 0, a2 = 0;
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    dev->GetRenderState(D3DRS_SRCBLEND, &src);
    dev->GetRenderState(D3DRS_DESTBLEND, &dst);
    dev->GetTextureStageState(0, D3DTSS_COLOROP, &cop);
    dev->GetTextureStageState(0, D3DTSS_ALPHAOP, &aop);
    dev->GetTextureStageState(0, D3DTSS_ALPHAARG1, &a1);
    dev->GetTextureStageState(0, D3DTSS_ALPHAARG2, &a2);
    IDirect3DBaseTexture9* t = nullptr;
    dev->GetTexture(0, &t);
    D3DFORMAT fmt = D3DFMT_UNKNOWN;
    if (t)
    {
        if (t->GetType() == D3DRTYPE_TEXTURE)
        {
            D3DSURFACE_DESC d;
            if (SUCCEEDED(static_cast<IDirect3DTexture9*>(t)->GetLevelDesc(0, &d))) fmt = d.Format;
        }
        t->Release();
    }
    const DWORD c0 = (vs & D3DFVF_DIFFUSE) && stride >= colour + 4 ? *reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(data) + colour) : 0;
    Log("pause draw: vs %lx n %u x %.0f..%.0f y %.0f..%.0f alpha %d..%d c0 %08lx tex %p fmt %d blend %lu %lu/%lu op %lu/%lu (%lu,%lu)", vs, count, minX, maxX,
        minY, maxY, minA, maxA, c0, t, fmt, blend, src, dst, cop, aop, a1, a2);
}

// Steel Blades: the pause menu's confirmation ("Do you really want to quit?") lies on a dark box
// of 75 % opacity (untextured quad, alpha 0xC0, colours about 0x101010) right over the menu's white
// text, which stays readable through it and mixes with the question. The box is drawn opaque.
static const void* SolidConfirmBox(DWORD vs, const void* data, UINT first, UINT count, UINT stride)
{
    if (!data || count != 4 || vs != (D3DFVF_XYZ | D3DFVF_DIFFUSE) || stride < 16 || !CameraPaused() || !CameraSteelBlades()) return data;
    const BYTE* v = static_cast<const BYTE*>(data) + first * stride;
    for (UINT i = 0; i < count; i++)
    {
        DWORD c = *reinterpret_cast<const DWORD*>(v + i * stride + 12);
        if ((c >> 24) != 0xC0 || ((c >> 16) & 255) > 0x40 || ((c >> 8) & 255) > 0x40 || (c & 255) > 0x40) return data;
    }
    static std::vector<BYTE> copy;
    size_t bytes = static_cast<size_t>(first + count) * stride;
    if (copy.size() < bytes) copy.resize(bytes);
    memcpy(copy.data(), data, bytes);
    for (UINT i = first; i < first + count; i++) copy[i * stride + 12 + 3] = 0xFF;
    static bool logged;
    if (!logged)
    {
        logged = true;
        Log("pause: confirmation box drawn solid");
    }
    return copy.data();
}

void Device8::PrepareHudDraw(const void* data, UINT stride, UINT count)
{
    LogPauseDraw(dev9_, vertexShader_, data, stride, count);
    if (iconDraw_ && orthoActive_)
    {
        ApplyHudProjection(0);
        return;
    }
    float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
    if (data && stride >= 12)
        for (UINT i = 0; i < count; i++)
        {
            const float* v = reinterpret_cast<const float*>(static_cast<const BYTE*>(data) + i * stride);
            minX = (std::min)(minX, v[0]);
            maxX = (std::max)(maxX, v[0]);
            minY = (std::min)(minY, v[1]);
            maxY = (std::max)(maxY, v[1]);
        }
    if (!orthoActive_ || DisplayAspect() <= 1.34 || !data || stride < 12) return;
    // full width of the picture in the game's 2D coordinates: x 0 .. 2/_11
    float width = gameProjection_._11 != 0 ? 2.0f / gameProjection_._11 : 0;
    bool fullWidth = minX <= 0.5f && maxX >= width - 0.5f;
    static int hudLog = -1;
    if (hudLog < 0) hudLog = GetEnvironmentVariableA("STEELBLADES_HUDLOG", nullptr, 0) ? 1 : 0;
    if (hudLog && CameraInMatch())
    {
        IDirect3DBaseTexture9* t = nullptr;
        dev9_->GetTexture(0, &t);
        if (t) t->Release();
        static std::vector<std::pair<void*, UINT>> seen;
        if (seen.size() < 200 && std::find(seen.begin(), seen.end(), std::make_pair(static_cast<void*>(t), count)) == seen.end())
        {
            seen.push_back({t, count});
            DWORD blend = 0, op = 0, aop = 0;
            dev9_->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
            dev9_->GetTextureStageState(0, D3DTSS_COLOROP, &op);
            dev9_->GetTextureStageState(0, D3DTSS_ALPHAOP, &aop);
            Log("hud: tex %p n %u fvf %lx stride %u  x %.1f..%.1f y %.1f..%.1f of %.1f x %.1f  blend %lu op %lu/%lu", t, count, vertexShader_, stride,
                minX, maxX, minY, maxY, width, gameProjection_._22 != 0 ? 2.0f / fabsf(gameProjection_._22) : 0.0f, blend, op, aop);
        }
    }
    if (fullWidth)
    {
        ApplyHudProjection(0);
        return;
    }
    // the box in clip space of the game's projection (2D draws: no rotation)
    const D3DMATRIX& g = gameProjection_;
    float x0 = minX * g._11 + g._41, x1 = maxX * g._11 + g._41;
    float y0 = minY * g._22 + g._42, y1 = maxY * g._22 + g._42;
    ApplyHudProjection(worldIdentity_ ? HudCorner((std::min)(x0, x1), (std::max)(x0, x1), (std::min)(y0, y1), (std::max)(y0, y1)) : 1);
}

// Steel Blades: the score board (top left, 2D) is drawn translucent so it does not hide play
// near the boards (steelblades.ini [steelblades] scoreboard = opacity in percent). Its draws
// modulate texture and vertex colour, so the vertex alpha is scaled (in a copy).
const void* Device8::FadeScoreboard(const void* data, UINT first, UINT count, UINT stride)
{
    float k = ScoreboardAlpha();
    // not in the pause menu: its boxes lie in the same corner (the quit confirmation was faded too)
    if (k >= 0.999f || !data || !orthoActive_ || labelOpen_ || iconDraw_ || CameraPaused() || (vertexShader_ & kShaderHandleBit) ||
        (vertexShader_ & D3DFVF_POSITION_MASK) != D3DFVF_XYZ || !(vertexShader_ & D3DFVF_DIFFUSE) || !CameraInMatch() ||
        gameProjection_._11 == 0 || gameProjection_._22 == 0)
        return data;
    UINT colour = 12 + ((vertexShader_ & D3DFVF_NORMAL) ? 12 : 0) + ((vertexShader_ & D3DFVF_PSIZE) ? 4 : 0);
    if (stride < colour + 4) return data;
    float width = 2.0f / fabsf(gameProjection_._11), height = 2.0f / fabsf(gameProjection_._22);
    const BYTE* v = static_cast<const BYTE*>(data);
    for (UINT i = first; i < first + count; i++)
    {
        const float* p = reinterpret_cast<const float*>(v + i * stride);
        // the board's stick graphic starts above the picture
        if (p[0] < -width * 0.1f || p[1] < -height * 0.2f || p[0] > width * 0.42f || p[1] > height * 0.26f) return data;  // not the score board
    }
    size_t bytes = static_cast<size_t>(first + count) * stride;
    if (fadeCopy_.size() < bytes) fadeCopy_.resize(bytes);
    memcpy(fadeCopy_.data(), data, bytes);
    for (UINT i = first; i < first + count; i++)
    {
        BYTE* a = fadeCopy_.data() + i * stride + colour + 3;
        *a = static_cast<BYTE>(*a * k + 0.5f);
    }
    return fadeCopy_.data();
}

// Text of the 2D menus (pause menu, intermission) comes as pretransformed vertices laid out over the
// whole back buffer: on a wide picture it is stretched and no longer sits in the centred 4:3 panels it
// belongs to. It lies on a 2D layer (z > 0); text placed in the 3D scene (player names) has z = 0 and
// already follows the wide view. Layer text is pulled into the centred 4:3 area; elements spanning
// the whole width stay as they are. Returns the vertices to draw (a copy when changed).
const void* Device8::CentreLayerText(const void* data, UINT first, UINT count, UINT stride)
{
    if (ProfileMode(8) && data && stride >= 16 && count && !(vertexShader_ & kShaderHandleBit) &&
        (vertexShader_ & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW)
    {
        // STEELBLADES_PROFILE=8: pretransformed draws in the 3D scene (player names, markers).
        static int logged = 0;
        const float* v0 = reinterpret_cast<const float*>(static_cast<const BYTE*>(data) + first * stride);
        IDirect3DBaseTexture9* sigTex = nullptr;
        dev9_->GetTexture(0, &sigTex);
        if (sigTex) sigTex->Release();
        static std::vector<std::pair<void*, UINT>> seen;  // texture and vertex count, logged once each
        bool fresh = std::find(seen.begin(), seen.end(), std::make_pair(static_cast<void*>(sigTex), count)) == seen.end();
        if (v0[2] <= 0.0f && logged < 300 && fresh)
        {
            seen.push_back({sigTex, count});
            logged++;
            float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
            for (UINT i = first; i < first + count; i++)
            {
                const float* v = reinterpret_cast<const float*>(static_cast<const BYTE*>(data) + i * stride);
                minX = (std::min)(minX, v[0]); maxX = (std::max)(maxX, v[0]);
                minY = (std::min)(minY, v[1]); maxY = (std::max)(maxY, v[1]);
            }
            // the first quad (4 vertices): its size
            float qMinX = 1e9f, qMaxX = -1e9f, qMinY = 1e9f, qMaxY = -1e9f;
            for (UINT i = first; i < first + (std::min)(count, 4u); i++)
            {
                const float* v = reinterpret_cast<const float*>(static_cast<const BYTE*>(data) + i * stride);
                qMinX = (std::min)(qMinX, v[0]); qMaxX = (std::max)(qMaxX, v[0]);
                qMinY = (std::min)(qMinY, v[1]); qMaxY = (std::max)(qMaxY, v[1]);
            }
            IDirect3DBaseTexture9* tex = nullptr;
            dev9_->GetTexture(0, &tex);
            D3DSURFACE_DESC d = {};
            if (tex)
            {
                if (tex->GetType() == D3DRTYPE_TEXTURE) static_cast<IDirect3DTexture9*>(tex)->GetLevelDesc(0, &d);
                tex->Release();
            }
            Log("scene2d: vs %08lx stride %u count %u box %.0f,%.0f %.0fx%.0f quad %.1fx%.1f z %.3f tex %p %ux%u fmt %d",
                vertexShader_, stride, count, minX, minY, maxX - minX, maxY - minY, qMaxX - qMinX, qMaxY - qMinY, v0[2], tex,
                d.Width, d.Height, d.Format);
        }
    }
    if (!data || stride < 16 || !count || (vertexShader_ & kShaderHandleBit) ||
        (vertexShader_ & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW || DisplayAspect() <= 1.34)
        return data;
    const BYTE* src = static_cast<const BYTE*>(data);
    float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
    for (UINT i = first; i < first + count; i++)
    {
        const float* v = reinterpret_cast<const float*>(src + i * stride);
        if (v[2] <= 0.0f) return data;  // in the 3D scene
        minX = (std::min)(minX, v[0]);
        maxX = (std::max)(maxX, v[0]);
        minY = (std::min)(minY, v[1]);
        maxY = (std::max)(maxY, v[1]);
    }
    D3DVIEWPORT9 vp = {};
    if (FAILED(dev9_->GetViewport(&vp)) || !vp.Width) return data;
    if (minX <= vp.X + 0.5f && maxX >= vp.X + vp.Width - 0.5f) return data;  // full width
    const float centre = vp.X + vp.Width * 0.5f;
    const float k = static_cast<float>((4.0 / 3.0) / DisplayAspect());
    // text of a top-corner overlay moves with its panel (HudCorner, pixels -> clip space, y down)
    const float sx = 2.0f / vp.Width, sy = 2.0f / vp.Height;
    int corner = HudCorner((minX - vp.X) * sx - 1, (maxX - vp.X) * sx - 1, 1 - (maxY - vp.Y) * sy, 1 - (minY - vp.Y) * sy);
    const float half = static_cast<float>(vp.Width) * (1 - k) / 2;
    const float shift = corner == 2 ? -half : corner == 3 ? half : 0.0f;
    static thread_local std::vector<BYTE> copy;
    copy.assign(src, src + (first + count) * stride);
    for (UINT i = first; i < first + count; i++)
    {
        float* v = reinterpret_cast<float*>(copy.data() + i * stride);
        v[0] = centre + (v[0] - centre) * k + shift;
    }
    return copy.data();
}

// Player name labels: the game writes them as pretransformed text in the 3D scene (z = 0, its 256x128
// font texture) and then draws the player's skill icons (hammer, bullseye ...) as 24-unit quads with its
// 2D projection right beside the text. Both are fixed pixel sizes made for 640x480 to 1024x768.
//  * The icons belong to the scene, not to the HUD: they keep the uncentred 2D projection on a wide
//    picture (centring squeezed them to 3/4 width and pulled them over the name, toward the middle).
//  * Text and icons are scaled together around the label (centre x, top y) by DisplayLabelScale.
// Returns the vertices to draw (a copy when changed); sets iconDraw_ for PrepareHudDraw.
const void* Device8::SceneLabel(const void* data, UINT first, UINT count, UINT stride)
{
    iconDraw_ = false;
    if (!data || stride < 16 || !count || (vertexShader_ & kShaderHandleBit))
    {
        labelOpen_ = false;
        return data;
    }
    const BYTE* src = static_cast<const BYTE*>(data);
    const DWORD position = vertexShader_ & D3DFVF_POSITION_MASK;
    D3DVIEWPORT9 vp = {};
    if (position == D3DFVF_XYZRHW)
    {
        labelOpen_ = false;
        if (reinterpret_cast<const float*>(src + first * stride)[2] > 0.0f) return data;  // a 2D layer
        IDirect3DBaseTexture9* tex = nullptr;
        dev9_->GetTexture(0, &tex);
        D3DSURFACE_DESC td = {};
        if (tex)
        {
            if (tex->GetType() == D3DRTYPE_TEXTURE) static_cast<IDirect3DTexture9*>(tex)->GetLevelDesc(0, &td);
            tex->Release();
        }
        if (td.Width != 256 || td.Height != 128 || FAILED(dev9_->GetViewport(&vp)) || !vp.Height) return data;
        float minX = 1e30f, maxX = -1e30f, minY = 1e30f;
        for (UINT i = first; i < first + count; i++)
        {
            const float* v = reinterpret_cast<const float*>(src + i * stride);
            if (v[2] > 0.0f) return data;
            minX = (std::min)(minX, v[0]);
            maxX = (std::max)(maxX, v[0]);
            minY = (std::min)(minY, v[1]);
        }
        labelOpen_ = true;
        labelX_ = (minX + maxX) * 0.5f;
        labelY_ = minY;
        labelScale_ = static_cast<float>(DisplayLabelScale(vp.Height));
        if (labelScale_ == 1.0f) return data;
        labelCopy_.assign(src, src + (first + count) * stride);
        for (UINT i = first; i < first + count; i++)
        {
            float* v = reinterpret_cast<float*>(labelCopy_.data() + i * stride);
            v[0] = labelX_ + (v[0] - labelX_) * labelScale_;
            v[1] = labelY_ + (v[1] - labelY_) * labelScale_;
        }
        return labelCopy_.data();
    }
    // an icon: right after a label, a quad with the game's 2D projection, next to the text
    const D3DMATRIX& p = gameProjection_;
    if (!labelOpen_ || position != D3DFVF_XYZ || count != 4 || !orthoActive_ || p._11 == 0 || p._22 == 0 ||
        FAILED(dev9_->GetViewport(&vp)) || !vp.Width || !vp.Height)
    {
        labelOpen_ = false;
        return data;
    }
    auto toPixel = [&](const float* v, float& x, float& y)
    {
        x = vp.X + (v[0] * p._11 + p._41 + 1.0f) * 0.5f * vp.Width;
        y = vp.Y + (1.0f - (v[1] * p._22 + p._42)) * 0.5f * vp.Height;
    };
    float cx = 0, cy = 0;
    for (UINT i = first; i < first + count; i++)
    {
        float x, y;
        toPixel(reinterpret_cast<const float*>(src + i * stride), x, y);
        cx += x * 0.25f;
        cy += y * 0.25f;
    }
    if (fabsf(cx - labelX_) > 400.0f || fabsf(cy - labelY_) > 60.0f)
    {
        labelOpen_ = false;
        return data;
    }
    iconDraw_ = true;
    if (labelScale_ == 1.0f) return data;
    labelCopy_.assign(src, src + (first + count) * stride);
    for (UINT i = first; i < first + count; i++)
    {
        float* v = reinterpret_cast<float*>(labelCopy_.data() + i * stride);
        float x, y;
        toPixel(v, x, y);
        x = labelX_ + (x - labelX_) * labelScale_;
        y = labelY_ + (y - labelY_) * labelScale_;
        v[0] = ((x - vp.X) / vp.Width * 2.0f - 1.0f - p._41) / p._11;
        v[1] = ((1.0f - (y - vp.Y) / vp.Height * 2.0f) - p._42) / p._22;
    }
    return labelCopy_.data();
}

// STEELBLADES_PROFILE=7: describe draws made with an orthographic projection (2D parts).
void Device8::DescribeOrthoDraw(const char* api, const void* data, UINT stride, UINT count)
{
    // STEELBLADES_PROFILE_AFTER=<s>: start logging that many seconds after the start (one screen).
    static int logged = 0;
    static DWORD after = ~0u, start = GetTickCount();
    if (after == ~0u)
    {
        char v[16] = {};
        after = GetEnvironmentVariableA("STEELBLADES_PROFILE_AFTER", v, sizeof v) ? strtoul(v, nullptr, 10) * 1000 : 0;
    }
    if (!ProfileMode(7) || (!orthoActive_ && !after) || logged >= 400 || GetTickCount() - start < after) return;
    if (after && !data) return;  // with a time window: only draws with vertices in memory (2D)
    logged++;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f, minZ = 1e9f, maxZ = -1e9f;
    if (data && stride >= 12)
        for (UINT i = 0; i < count; i++)
        {
            const float* v = reinterpret_cast<const float*>(static_cast<const BYTE*>(data) + i * stride);
            minX = (std::min)(minX, v[0]); maxX = (std::max)(maxX, v[0]);
            minY = (std::min)(minY, v[1]); maxY = (std::max)(maxY, v[1]);
            minZ = (std::min)(minZ, v[2]); maxZ = (std::max)(maxZ, v[2]);
        }
    DWORD zEnable = 0, zFunc = 0, zWrite = 0, blend = 0, alphaTest = 0;
    dev9_->GetRenderState(D3DRS_ZENABLE, &zEnable);
    dev9_->GetRenderState(D3DRS_ZFUNC, &zFunc);
    dev9_->GetRenderState(D3DRS_ZWRITEENABLE, &zWrite);
    dev9_->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    dev9_->GetRenderState(D3DRS_ALPHATESTENABLE, &alphaTest);
    IDirect3DBaseTexture9* tex = nullptr;
    dev9_->GetTexture(0, &tex);
    if (tex) tex->Release();
    Log("%s draw %s: vs %08lx stride %u count %u x %.1f..%.1f y %.1f..%.1f z %.4f..%.4f zen %lu zfunc %lu zw %lu blend %lu atest %lu tex %p bias %08lx",
        orthoActive_ ? "ortho" : "other", api, vertexShader_, stride, count, minX, maxX, minY, maxY, minZ, maxZ, zEnable, zFunc, zWrite, blend, alphaTest, tex, zBias_);
}

// Managed textures written since their last use reach video memory here, once per change.
void Device8::FlushBoundTextures()
{
    GfxNoteDraw(dev9_, !(vertexShader_ & kShaderHandleBit) && (orthoActive_ || (vertexShader_ & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW),
                gameTarget_);
    for (auto* t : textures_)
        if (t) FlushTexture(t);
}

// STEELBLADES_PROFILE=9 (STEELBLADES_PROFILE_AFTER=<s>): every texture used by a draw, once, with
// its size and format, the vertex format and the vertex count; to find what draws an element.
static void ProfileTextureUse(IDirect3DDevice9Ex* dev, DWORD vs, const char* api, UINT vertices)
{
    static DWORD after = ~0u, start = GetTickCount();
    if (after == ~0u)
    {
        char v[16] = {};
        after = GetEnvironmentVariableA("STEELBLADES_PROFILE_AFTER", v, sizeof v) ? strtoul(v, nullptr, 10) * 1000 : 0;
    }
    if (GetTickCount() - start < after) return;
    IDirect3DBaseTexture9* tex = nullptr;
    dev->GetTexture(0, &tex);
    if (!tex) return;
    tex->Release();
    static std::vector<std::pair<void*, DWORD>> seen;
    auto key = std::make_pair(static_cast<void*>(tex), vs);
    if (seen.size() > 2000 || std::find(seen.begin(), seen.end(), key) != seen.end()) return;
    seen.push_back(key);
    D3DSURFACE_DESC d = {};
    if (tex->GetType() == D3DRTYPE_TEXTURE) static_cast<IDirect3DTexture9*>(tex)->GetLevelDesc(0, &d);
    Log("texuse: %s vs %08lx vertices %u tex %p %ux%u fmt %d at %.1f s", api, vs, vertices, tex, d.Width, d.Height, d.Format,
        (GetTickCount() - start) / 1000.0);
}

// STEELBLADES_PROFILE=10: the draws around the player name labels (pretransformed text in the 3D scene).
static void LogLabelNeighbours(IDirect3DDevice9* dev, DWORD vs, const char* api, const void* data, UINT stride, UINT count)
{
    static char ring[8][200];
    static int ringPos, after, labels;
    if (labels >= 12 && !after) return;
    char d[200];
    float minX = 0, maxX = 0, minY = 0, maxY = 0, z = 0;
    if (data && stride >= 12 && count)
    {
        minX = minY = 1e9f; maxX = maxY = -1e9f;
        for (UINT i = 0; i < count; i++)
        {
            const float* v = reinterpret_cast<const float*>(static_cast<const BYTE*>(data) + i * stride);
            minX = (std::min)(minX, v[0]); maxX = (std::max)(maxX, v[0]);
            minY = (std::min)(minY, v[1]); maxY = (std::max)(maxY, v[1]);
        }
        z = reinterpret_cast<const float*>(data)[2];
    }
    IDirect3DBaseTexture9* tex = nullptr;
    dev->GetTexture(0, &tex);
    D3DSURFACE_DESC td = {};
    if (tex)
    {
        if (tex->GetType() == D3DRTYPE_TEXTURE) static_cast<IDirect3DTexture9*>(tex)->GetLevelDesc(0, &td);
        tex->Release();
    }
    D3DMATRIX w = {};
    dev->GetTransform(D3DTS_PROJECTION, &w);  // the projection really used: scale and offset
    sprintf_s(d, "%s vs %08lx stride %u n %u box %.1f,%.1f %.1fx%.1f z %.3f tex %p %ux%u proj %.6f %.6f %.4f %.4f %.4f", api, vs, stride, count,
              minX, minY, maxX - minX, maxY - minY, z, static_cast<void*>(tex), td.Width, td.Height, w._11, w._22, w._41, w._42, w._44);
    bool label = data && stride == 28 && (vs & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW && z <= 0.0f && td.Width == 256 && td.Height == 128;
    static DWORD lastLabel;
    if (label && !after && labels < 12 && GetTickCount() - lastLabel > 3000)
    {
        lastLabel = GetTickCount();
        labels++;
        g_labelShot = labels;
        Log("label %d, draws before:", labels);
        for (int i = 0; i < 8; i++)
            if (ring[(ringPos + i) % 8][0]) Log("  - %s", ring[(ringPos + i) % 8]);
        Log("  * %s", d);
        after = 8;
        return;
    }
    if (after)
    {
        Log("  + %s", d);
        after--;
    }
    strcpy_s(ring[ringPos], d);
    ringPos = (ringPos + 1) % 8;
}

HRESULT __stdcall Device8::DrawPrimitive(D3DPRIMITIVETYPE type, UINT start, UINT count)
{
    DescribeOrthoDraw("VB", nullptr, strides_[0], count);
    if (ProfileMode(10)) LogLabelNeighbours(dev9_, vertexShader_, "VB", nullptr, strides_[0], count);
    labelOpen_ = iconDraw_ = false;
    if (ProfileMode(9)) ProfileTextureUse(dev9_, vertexShader_, "VB", count);
    if (orthoActive_ && DisplayAspect() > 1.34) ApplyHudProjection(1);
    PerfCount(PerfDraw);
    PerfScope timing(TimeDraw);
    FlushBoundTextures();
    if (DiagnoseDraw()) return D3D_OK;
    return dev9_->DrawPrimitive(type, start, count);
}

// STEELBLADES_DIAG_DRAWS=<seconds>: after that many seconds of rendering, log the vertex shader
// constants once for every shader that draws, then skip the draws of one shader after the other
// for 3 seconds each and save a frame meanwhile (skip-vsNNN.bmp): shows what each shader draws.
bool Device8::DiagnoseDraw()
{
    static DWORD after = 0xFFFFFFFF, start = 0;
    if (after == 0xFFFFFFFF)
    {
        char v[16] = {};
        after = GetEnvironmentVariableA("STEELBLADES_DIAG_DRAWS", v, sizeof v) ? strtoul(v, nullptr, 10) * 1000 : 0;
        start = GetTickCount();
    }
    if (!after || GetTickCount() - start < after) return false;
    VertexShader8* vs = nullptr;
    if (vertexShader_ & kShaderHandleBit)
    {
        std::lock_guard<std::mutex> l(shaderLock_);
        auto it = vertexShaders_.find(vertexShader_);
        if (it != vertexShaders_.end()) vs = it->second;
    }
    int id = vs ? vs->id : -static_cast<int>(vertexShader_);  // fixed function: negative FVF code
    static std::vector<int> seen;
    bool known = false;
    for (int d : seen)
        if (d == id) known = true;
    if (!known && seen.size() < 80)
    {
        seen.push_back(id);
        if (vs)
        {
            float c[96 * 4] = {};
            dev9_->GetVertexShaderConstantF(0, c, 96);
            int psId = 0;
            {
                std::lock_guard<std::mutex> l(shaderLock_);
                auto it = pixelShaders_.find(pixelShader_);
                if (it != pixelShaders_.end()) psId = it->second->id;
            }
            DWORD blend = 0, src = 0, dst = 0, atest = 0, zwrite = 0;
            dev9_->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
            dev9_->GetRenderState(D3DRS_SRCBLEND, &src);
            dev9_->GetRenderState(D3DRS_DESTBLEND, &dst);
            dev9_->GetRenderState(D3DRS_ALPHATESTENABLE, &atest);
            dev9_->GetRenderState(D3DRS_ZWRITEENABLE, &zwrite);
            Log("diag draw: vs%03d ps%03d (handle %08lx) blend %lu %lu/%lu alphatest %lu zwrite %lu", vs->id, psId, pixelShader_,
                blend, src, dst, atest, zwrite);
            for (DWORD st = 0; st < 2; st++)
            {
                IDirect3DBaseTexture8* t8 = textures_[st];
                if (!t8)
                {
                    Log("  stage %lu: none", st);
                    continue;
                }
                IDirect3DBaseTexture9* g = GpuTexture(t8);
                IDirect3DBaseTexture9* cpuTex = CpuTexture(t8);
                if (g && g->GetType() == D3DRTYPE_TEXTURE)
                {
                    D3DSURFACE_DESC sd;
                    static_cast<IDirect3DTexture9*>(g)->GetLevelDesc(0, &sd);
                    Log("  stage %lu: %ux%u fmt %d pool %d usage %lx levels %lu shadow %s", st, sd.Width, sd.Height, sd.Format, sd.Pool,
                        sd.Usage, g->GetLevelCount(), cpuTex && cpuTex != g ? "yes" : "no");
                    // Save the system-memory copy of uncompressed 32-bit textures.
                    IDirect3DTexture9* cpu = cpuTex ? static_cast<IDirect3DTexture9*>(cpuTex) : nullptr;
                    if (cpu && (sd.Format == D3DFMT_DXT1 || sd.Format == D3DFMT_DXT3 || sd.Format == D3DFMT_DXT5))
                    {
                        D3DLOCKED_RECT lr;
                        if (SUCCEEDED(cpu->LockRect(0, &lr, nullptr, D3DLOCK_READONLY)))
                        {
                            char path[MAX_PATH];
                            GetModuleFileNameA(GetModuleHandleA("d3d8.dll"), path, MAX_PATH);
                            if (char* e = strrchr(path, '\\')) e[1] = 0;
                            char name[64];
                            sprintf_s(name, "tex-vs%03d-stage%lu-%ux%u-fmt%x.raw", vs->id, st, sd.Width, sd.Height, sd.Format);
                            strcat_s(path, name);
                            FILE* f = nullptr;
                            if (fopen_s(&f, path, "wb") == 0 && f)
                            {
                                fwrite(lr.pBits, lr.Pitch, (sd.Height + 3) / 4, f);
                                fclose(f);
                            }
                            cpu->UnlockRect(0);
                        }
                    }
                    if (cpu && (sd.Format == D3DFMT_A8R8G8B8 || sd.Format == D3DFMT_X8R8G8B8))
                    {
                        D3DLOCKED_RECT lr;
                        if (SUCCEEDED(cpu->LockRect(0, &lr, nullptr, D3DLOCK_READONLY)))
                        {
                            char path[MAX_PATH];
                            GetModuleFileNameA(GetModuleHandleA("d3d8.dll"), path, MAX_PATH);
                            if (char* e = strrchr(path, '\\')) e[1] = 0;
                            char name[64];
                            sprintf_s(name, "tex-vs%03d-stage%lu.bmp", vs->id, st);
                            strcat_s(path, name);
                            FILE* f = nullptr;
                            if (fopen_s(&f, path, "wb") == 0 && f)
                            {
                                DWORD size = sd.Width * sd.Height * 4;
                                BITMAPFILEHEADER fh = {0x4D42, 54 + size, 0, 0, 54};
                                BITMAPINFOHEADER ih = {sizeof ih, (LONG)sd.Width, -(LONG)sd.Height, 1, 32, BI_RGB, size, 2835, 2835, 0, 0};
                                fwrite(&fh, sizeof fh, 1, f);
                                fwrite(&ih, sizeof ih, 1, f);
                                for (UINT y = 0; y < sd.Height; y++) fwrite(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch, sd.Width * 4, 1, f);
                                fclose(f);
                            }
                            cpu->UnlockRect(0);
                        }
                    }
                }
                DWORD op = 0, a1 = 0, a2 = 0, aop = 0, tci = 0;
                dev9_->GetTextureStageState(st, D3DTSS_COLOROP, &op);
                dev9_->GetTextureStageState(st, D3DTSS_COLORARG1, &a1);
                dev9_->GetTextureStageState(st, D3DTSS_COLORARG2, &a2);
                dev9_->GetTextureStageState(st, D3DTSS_ALPHAOP, &aop);
                dev9_->GetTextureStageState(st, D3DTSS_TEXCOORDINDEX, &tci);
                Log("  stage %lu ops: color %lu (%lu,%lu) alpha %lu texcoord %lx", st, op, a1, a2, aop, tci);
            }
            for (int r = 0; r < 96; r++)
                if (c[r * 4] || c[r * 4 + 1] || c[r * 4 + 2] || c[r * 4 + 3])
                    Log("  c%d = %.4g %.4g %.4g %.4g", r, c[r * 4], c[r * 4 + 1], c[r * 4 + 2], c[r * 4 + 3]);
        }
        else
        {
            Log("diag draw: fixed function fvf %08lx ps %08lx", vertexShader_, pixelShader_);
        }
    }
    // Index values of the skinned shaders (mov a0.x, c33.x): distinct values seen, with the block.
    if (vs && (vs->id == 23 || vs->id == 39))
    {
        static std::vector<float> idx;
        float c33[4];
        dev9_->GetVertexShaderConstantF(33, c33, 1);
        bool have = false;
        for (float v : idx)
            if (v == c33[0]) have = true;
        if (!have && idx.size() < 24)
        {
            idx.push_back(c33[0]);
            int a0 = static_cast<int>(floorf(c33[0]));
            float blk[4 * 10] = {};
            if (a0 >= 0 && 4 + a0 + 10 <= 96) dev9_->GetVertexShaderConstantF(4 + a0, blk, 10);
            Log("diag index: vs%03d c33.x = %.6f (floor %d) block c%d: %.3g %.3g %.3g | %.3g %.3g %.3g | ... c%d: %.3g %.3g %.3g",
                vs->id, c33[0], a0, 4 + a0, blk[0], blk[1], blk[2], blk[4], blk[5], blk[6], 12 + a0, blk[32], blk[33], blk[34]);
        }
    }
    // Skip cycle: phase k (3 s each, starting 2 s after the first log) skips shader seen[k].
    DWORD t = GetTickCount() - start - after;
    if (t < 2000) return false;
    // STEELBLADES_DIAG_ONLY=39,23: cycle only through these vertex shaders (repeated 4 times).
    static std::vector<int> only;
    static bool onlyRead = false;
    if (!onlyRead)
    {
        onlyRead = true;
        char v[128] = {};
        if (GetEnvironmentVariableA("STEELBLADES_DIAG_ONLY", v, sizeof v))
            for (char* p = v; *p;)
            {
                only.push_back(strtol(p, &p, 10));
                while (*p == ',' || *p == ' ') p++;
            }
    }
    const std::vector<int>& order = only.empty() ? seen : only;
    size_t phase = (t - 2000) / 3000;
    size_t total = only.empty() ? order.size() : order.size() * 4;
    if (phase >= total) return false;
    int target = order[phase % order.size()];
    if (diagSkip_ != target) diagCaptured_ = 0x7FFFFFFF;
    diagSkip_ = target;
    return id == target;
}

HRESULT __stdcall Device8::DrawIndexedPrimitive(D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT startIndex, UINT count)
{
    DescribeOrthoDraw("IndexedVB", nullptr, strides_[0], numVertices);
    if (ProfileMode(10)) LogLabelNeighbours(dev9_, vertexShader_, "IndexedVB", nullptr, strides_[0], numVertices);
    labelOpen_ = iconDraw_ = false;
    if (ProfileMode(9)) ProfileTextureUse(dev9_, vertexShader_, "IndexedVB", numVertices);
    if (orthoActive_ && DisplayAspect() > 1.34) ApplyHudProjection(1);
    PerfCount(PerfDraw);
    PerfScope timing(TimeDraw);
    FlushBoundTextures();
    if (DiagnoseDraw()) return D3D_OK;
    PerfPrimitives(count);
    if (g_lodSurvey) LodSurveyDraw(vertexShader_, numVertices, count);
    return dev9_->DrawIndexedPrimitive(type, (INT)baseVertexIndex_, minIndex, numVertices, startIndex, count);
}

namespace {
// NHL 2004 draws its 2D overlays (pause menu, HUD, markers) from user memory with a fixed vertex format
// and never unbinds the pixel shader of its last 3D draw. On the hardware it was made for, those
// overlays went through the fixed-function pixel pipeline: alpha-0 depth masks stayed invisible and the
// menu panels translucent blue. Under Direct3D 9 the leftover ps_1_1 (t1 * v1 + v0 * t0) turns them
// into opaque black boxes that cover the menu text. Such draws therefore run without the pixel shader.
// Only these draws: no buffer-based draw combines a fixed vertex format with a pixel shader.
struct FixedFunctionPixels
{
    IDirect3DDevice9* dev;
    IDirect3DPixelShader9* ps = nullptr;
    FixedFunctionPixels(IDirect3DDevice9* d, bool active) : dev(d)
    {
        if (active && SUCCEEDED(dev->GetPixelShader(&ps)) && ps) dev->SetPixelShader(nullptr);
    }
    ~FixedFunctionPixels()
    {
        if (!ps) return;
        dev->SetPixelShader(ps);
        ps->Release();
    }
};
}  // namespace

HRESULT __stdcall Device8::DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT count, const void* data, UINT stride)
{
    UINT vertices = type == D3DPT_TRIANGLESTRIP || type == D3DPT_TRIANGLEFAN ? count + 2
                    : type == D3DPT_TRIANGLELIST ? count * 3 : type == D3DPT_LINELIST ? count * 2
                    : type == D3DPT_LINESTRIP ? count + 1 : count;
    DescribeOrthoDraw("UP", data, stride, vertices);
    if (ProfileMode(10)) LogLabelNeighbours(dev9_, vertexShader_, "UP", data, stride, vertices);
    if (ProfileMode(9)) ProfileTextureUse(dev9_, vertexShader_, "UP", vertices);
    data = SceneLabel(data, 0, vertices, stride);
    if ((labelOpen_ || iconDraw_) && CameraHidesLabels()) return D3D_OK;  // Steel Blades period-start scene
    PrepareHudDraw(data, stride, vertices);
    data = SolidConfirmBox(vertexShader_, data, 0, vertices, stride);
    data = FadeScoreboard(data, 0, vertices, stride);
    PerfCount(PerfDraw);
    PerfScope timing(TimeDraw);
    FlushBoundTextures();
    Replace<IDirect3DVertexBuffer8>(streams_[0], nullptr);  // both runtimes unbind stream 0
    FixedFunctionPixels fixedPixels(dev9_, pixelShader_ && !(vertexShader_ & kShaderHandleBit));
    return dev9_->DrawPrimitiveUP(type, count, CentreLayerText(data, 0, vertices, stride), stride);
}

HRESULT __stdcall Device8::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT count, const void* indices, D3DFORMAT indexFmt, const void* data, UINT stride)
{
    DescribeOrthoDraw("IndexedUP", static_cast<const BYTE*>(data) + minIndex * stride, stride, numVertices);
    if (ProfileMode(10)) LogLabelNeighbours(dev9_, vertexShader_, "IndexedUP", static_cast<const BYTE*>(data) + minIndex * stride, stride, numVertices);
    if (ProfileMode(9)) ProfileTextureUse(dev9_, vertexShader_, "IndexedUP", numVertices);
    data = SceneLabel(data, minIndex, numVertices, stride);
    if ((labelOpen_ || iconDraw_) && CameraHidesLabels()) return D3D_OK;
    PrepareHudDraw(static_cast<const BYTE*>(data) + minIndex * stride, stride, numVertices);
    data = SolidConfirmBox(vertexShader_, data, minIndex, numVertices, stride);
    data = FadeScoreboard(data, minIndex, numVertices, stride);
    PerfCount(PerfDraw);
    PerfScope timing(TimeDraw);
    FlushBoundTextures();
    Replace<IDirect3DVertexBuffer8>(streams_[0], nullptr);
    Replace<IDirect3DIndexBuffer8>(indices_, nullptr);
    FixedFunctionPixels fixedPixels(dev9_, pixelShader_ && !(vertexShader_ & kShaderHandleBit));
    return dev9_->DrawIndexedPrimitiveUP(type, minIndex, numVertices, count, indices, indexFmt, CentreLayerText(data, minIndex, numVertices, stride), stride);
}

HRESULT __stdcall Device8::ProcessVertices(UINT srcStart, UINT destIndex, UINT count, IDirect3DVertexBuffer8* dest, DWORD flags)
{
    HRESULT hr = dev9_->ProcessVertices(srcStart, destIndex, count, VB9(dest), nullptr, flags);
    LOG_FAIL(hr, "ProcessVertices");
    return hr;
}

// ---------------------------------------------------------------- shaders

HRESULT __stdcall Device8::CreateVertexShader(const DWORD* decl, const DWORD* function, DWORD* handle, DWORD)
{
    PerfCount(PerfCreateShader);
    if (!decl || !handle) return D3DERR_INVALIDCALL;
    auto* vs = new VertexShader8();
    HRESULT hr = BuildVertexShader(dev9_, decl, function, *vs);
    if (FAILED(hr))
    {
        if (vs->decl9) vs->decl9->Release();
        delete vs;
        return hr;
    }
    std::lock_guard<std::mutex> l(shaderLock_);
    *handle = kShaderHandleBit | nextShaderId_++;
    vertexShaders_[*handle] = vs;
    return D3D_OK;
}

HRESULT __stdcall Device8::SetVertexShader(DWORD handle)
{
    VertexShader8* vs = nullptr;
    if (handle & kShaderHandleBit)
    {
        std::lock_guard<std::mutex> l(shaderLock_);
        auto it = vertexShaders_.find(handle);
        if (it != vertexShaders_.end()) vs = it->second;
    }
    vertexShader_ = handle;
    if (!vs)  // a flexible vertex format code
    {
        dev9_->SetVertexShader(nullptr);
        return dev9_->SetFVF(handle);
    }
    dev9_->SetVertexDeclaration(vs->decl9);
    HRESULT hr = dev9_->SetVertexShader(vs->vs9);
    for (auto& c : vs->constants)
        dev9_->SetVertexShaderConstantF(c.first, c.second.data(), (UINT)c.second.size() / 4);
    return hr;
}

HRESULT __stdcall Device8::GetVertexShader(DWORD* handle)
{
    if (!handle) return D3DERR_INVALIDCALL;
    *handle = vertexShader_;
    return D3D_OK;
}

HRESULT __stdcall Device8::DeleteVertexShader(DWORD handle)
{
    std::lock_guard<std::mutex> l(shaderLock_);
    auto it = vertexShaders_.find(handle);
    if (it == vertexShaders_.end()) return D3DERR_INVALIDCALL;
    if (vertexShader_ == handle)
    {
        dev9_->SetVertexShader(nullptr);
        vertexShader_ = 0;
    }
    if (it->second->decl9) it->second->decl9->Release();
    if (it->second->vs9) it->second->vs9->Release();
    delete it->second;
    vertexShaders_.erase(it);
    return D3D_OK;
}

HRESULT __stdcall Device8::SetVertexShaderConstant(DWORD reg, const void* data, DWORD count)
{
    if (ProfileMode(5) && reg == 0 && count >= 4)
    {
        static int n = 0;
        if (n++ % 5000 == 0 && n < 30000)
        {
            const float* f = static_cast<const float*>(data);
            Log("c0-c3: %.4g %.4g %.4g %.4g / %.4g %.4g %.4g %.4g", f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
            LogCallers("c0-c3", _AddressOfReturnAddress());
        }
    }
    // Frame statistics: the first camera matrix (c0..c3) of each frame, to see whether the
    // picture changes from frame to frame.
    if (reg == 0 && count >= 4 && !cameraTaken_)
    {
        const DWORD* w = static_cast<const DWORD*>(data);
        DWORD hsh = 2166136261u;
        for (int i = 0; i < 16; i++) hsh = (hsh ^ w[i]) * 16777619u;
        cameraHash_ = hsh;
        cameraTaken_ = true;
    }
    return dev9_->SetVertexShaderConstantF(reg, static_cast<const float*>(data), count);
}

HRESULT __stdcall Device8::GetVertexShaderConstant(DWORD reg, void* data, DWORD count)
{
    return dev9_->GetVertexShaderConstantF(reg, static_cast<float*>(data), count);
}

static HRESULT CopyTokens(const std::vector<DWORD>& tokens, void* data, DWORD* size)
{
    if (!size) return D3DERR_INVALIDCALL;
    DWORD bytes = (DWORD)(tokens.size() * sizeof(DWORD));
    if (!data)
    {
        *size = bytes;
        return D3D_OK;
    }
    if (*size < bytes) return D3DERR_INVALIDCALL;
    memcpy(data, tokens.data(), bytes);
    *size = bytes;
    return D3D_OK;
}

HRESULT __stdcall Device8::GetVertexShaderDeclaration(DWORD handle, void* data, DWORD* size)
{
    std::lock_guard<std::mutex> l(shaderLock_);
    auto it = vertexShaders_.find(handle);
    return it == vertexShaders_.end() ? D3DERR_INVALIDCALL : CopyTokens(it->second->declaration, data, size);
}

HRESULT __stdcall Device8::GetVertexShaderFunction(DWORD handle, void* data, DWORD* size)
{
    std::lock_guard<std::mutex> l(shaderLock_);
    auto it = vertexShaders_.find(handle);
    return it == vertexShaders_.end() ? D3DERR_INVALIDCALL : CopyTokens(it->second->function, data, size);
}

HRESULT __stdcall Device8::SetStreamSource(UINT stream, IDirect3DVertexBuffer8* vb, UINT stride)
{
    if (stream >= 16) return D3DERR_INVALIDCALL;
    Replace(streams_[stream], vb);
    strides_[stream] = stride;
    return dev9_->SetStreamSource(stream, VB9(vb), 0, stride);
}

HRESULT __stdcall Device8::GetStreamSource(UINT stream, IDirect3DVertexBuffer8** vb, UINT* stride)
{
    if (stream >= 16 || !vb || !stride) return D3DERR_INVALIDCALL;
    *vb = streams_[stream];
    if (*vb) (*vb)->AddRef();
    *stride = strides_[stream];
    return D3D_OK;
}

HRESULT __stdcall Device8::SetIndices(IDirect3DIndexBuffer8* ib, UINT baseVertex)
{
    Replace(indices_, ib);
    baseVertexIndex_ = baseVertex;
    return dev9_->SetIndices(IB9(ib));
}

HRESULT __stdcall Device8::GetIndices(IDirect3DIndexBuffer8** ib, UINT* baseVertex)
{
    if (!ib || !baseVertex) return D3DERR_INVALIDCALL;
    *ib = indices_;
    if (*ib) (*ib)->AddRef();
    *baseVertex = baseVertexIndex_;
    return D3D_OK;
}

HRESULT __stdcall Device8::CreatePixelShader(const DWORD* function, DWORD* handle)
{
    PerfCount(PerfCreateShader);
    if (!function || !handle) return D3DERR_INVALIDCALL;
    auto* ps = new PixelShader8();
    HRESULT hr = BuildPixelShader(dev9_, function, *ps);
    if (FAILED(hr))
    {
        delete ps;
        return hr;
    }
    std::lock_guard<std::mutex> l(shaderLock_);
    *handle = nextShaderId_++;
    pixelShaders_[*handle] = ps;
    return D3D_OK;
}

HRESULT __stdcall Device8::SetPixelShader(DWORD handle)
{
    IDirect3DPixelShader9* ps9 = nullptr;
    if (handle)
    {
        std::lock_guard<std::mutex> l(shaderLock_);
        auto it = pixelShaders_.find(handle);
        if (it == pixelShaders_.end())
        {
            static int unknown;
            if (unknown++ < 20) Log("SetPixelShader: unknown handle %08lx", handle);
            return D3DERR_INVALIDCALL;
        }
        ps9 = it->second->ps9;
    }
    pixelShader_ = handle;
    return dev9_->SetPixelShader(ps9);
}

HRESULT __stdcall Device8::GetPixelShader(DWORD* handle)
{
    if (!handle) return D3DERR_INVALIDCALL;
    *handle = pixelShader_;
    return D3D_OK;
}

HRESULT __stdcall Device8::DeletePixelShader(DWORD handle)
{
    std::lock_guard<std::mutex> l(shaderLock_);
    auto it = pixelShaders_.find(handle);
    if (it == pixelShaders_.end()) return D3DERR_INVALIDCALL;
    if (pixelShader_ == handle)
    {
        dev9_->SetPixelShader(nullptr);
        pixelShader_ = 0;
    }
    if (it->second->ps9) it->second->ps9->Release();
    delete it->second;
    pixelShaders_.erase(it);
    return D3D_OK;
}

HRESULT __stdcall Device8::SetPixelShaderConstant(DWORD reg, const void* data, DWORD count)
{
    return dev9_->SetPixelShaderConstantF(reg, static_cast<const float*>(data), count);
}

HRESULT __stdcall Device8::GetPixelShaderConstant(DWORD reg, void* data, DWORD count)
{
    return dev9_->GetPixelShaderConstantF(reg, static_cast<float*>(data), count);
}

HRESULT __stdcall Device8::GetPixelShaderFunction(DWORD handle, void* data, DWORD* size)
{
    std::lock_guard<std::mutex> l(shaderLock_);
    auto it = pixelShaders_.find(handle);
    return it == pixelShaders_.end() ? D3DERR_INVALIDCALL : CopyTokens(it->second->function, data, size);
}

HRESULT __stdcall Device8::DrawRectPatch(UINT h, const float* s, const D3DRECTPATCH_INFO* i) { return dev9_->DrawRectPatch(h, s, i); }
HRESULT __stdcall Device8::DrawTriPatch(UINT h, const float* s, const D3DTRIPATCH_INFO* i) { return dev9_->DrawTriPatch(h, s, i); }
HRESULT __stdcall Device8::DeletePatch(UINT h) { return dev9_->DeletePatch(h); }
