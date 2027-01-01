// Steel Blades d3d8.dll: Direct3D 8 implemented on Direct3D 9Ex.
#pragma once
#define INITGUID
#include "d3d8iface.h"
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <vector>

void Log(const char* fmt, ...);
// camera.cpp
void CameraNoteViewport(void* viewport);
void CameraFrame();
void CameraInstall();
bool CameraHidesLabels();
bool CameraSteelBlades();
const float* CameraMainViewProj();
bool CameraInMatch();
bool CameraPaused();
// clock.cpp: the score clock design picked in the launcher
void ScoreClockInstall();
void ScoreClockFrame();
void ScoreClockOverlay(IDirect3DDevice9Ex* dev);
void ScoreClockDeviceGone(IDirect3DDevice9Ex* dev);
// registry.cpp: Install Dir and start pages always this profile's (another NHL 2004 install can't take over)
void InstallRegistryGuard(HINSTANCE dll);
// gfx.cpp: anti-aliasing, anisotropic filtering, sharpening, bloom ([display] aa, af, sharpen, bloom)
void GfxInstall(const char* ini);
void GfxNoteDraw(IDirect3DDevice9Ex* dev, bool flat, IDirect3DSurface9* gameTarget);  // every draw: 2D (HUD) or 3D (scene)
void GfxSceneEffects(IDirect3DDevice9Ex* dev, IDirect3DSurface9* gameTarget);  // at Present, before the overlays
D3DMULTISAMPLE_TYPE GfxMultisample(IDirect3DDevice9Ex* dev, D3DFORMAT depth, bool lockable);
void GfxSamplerState(IDirect3DDevice9Ex* dev, DWORD stage, D3DSAMPLERSTATETYPE s, DWORD& value);
HRESULT GfxPresent(IDirect3DDevice9Ex* dev, IDirect3DSurface9* gameTarget, IDirect3DSurface9* bb, const RECT& fit);
void GfxDeviceGone(IDirect3DDevice9Ex* dev);
// arrow.cpp
void OverlayDraw(IDirect3DDevice9Ex* dev);
struct OverlayVtx
{
    float x, y, z, rhw;
    D3DCOLOR c;
};
void OverlayTriangles(IDirect3DDevice9Ex* dev, const OverlayVtx* v, int n);
// Releases what the overlays keep of a device (called when the game's device goes away: a kept
// reference would keep the old swap chain on the window and the next CreateDeviceEx would fail).
void OverlayDeviceGone(IDirect3DDevice9Ex* dev);
struct OverlayTexVtx
{
    float x, y, z, rhw;
    D3DCOLOR c;
    float u, v;
};
void OverlayTexturedTriangles(IDirect3DDevice9Ex* dev, const OverlayTexVtx* v, int n, IDirect3DTexture9* tex);
// the same with the texture's colours (times the vertex colour), for pictures
void OverlayImageTriangles(IDirect3DDevice9Ex* dev, const OverlayTexVtx* v, int n, IDirect3DTexture9* tex);
// loadscreen.cpp (both games): the loading screen before a match waits for a button
void LoadScreenInstall(bool steelBlades);
void MusicInstall();  // music.cpp: the jukebox plays the soundtrack picked in the launcher
void LoadScreenOverlay(IDirect3DDevice9Ex* dev);
void LoadScreenDeviceGone(IDirect3DDevice9Ex* dev);
// gamepad.cpp
WORD PadButtonsAny();
bool GameWindowInFront();
void FightOverlay(IDirect3DDevice9Ex* dev);
void ArrowInstall(bool steelBlades);
void FightInstall(bool steelBlades, const char* ini);
void FightFrame();
// fight.cpp: the match's teams (logo files of fe/nhl/images2/logos, names), read from the menu
// at the start of a match; true when the fight display wants them (Steel Blades, fight camera bos)
bool FightWantsTeams();
int FightStateNow();
void FightSetTeams(const wchar_t* homeLogo, const wchar_t* awayLogo, const wchar_t* homeName, const wchar_t* awayName);
void FightDeviceGone(IDirect3DDevice9Ex* dev);
// Blades of Steel fight camera (fight.cpp: [steelblades] fightcam=bos): active from the fight's
// set-up to the knock-out; the fighters' positions on the ice (x across, y height, z along).
bool FightCameraActive();
bool FightPositionCandidates(float pairs[2][2][3], bool valid[2]);
// camera.cpp: horizontal place of a world point in the fight camera's view (< 0 left of the
// middle), false while the fight camera is not on.
bool CameraFightScreenX(const float p[3], float* x);
// camera.cpp: the fighters' positions the fight camera settled on (false: not known)
bool CameraFightFighters(float a[3], float b[3]);
void AutoKeyPressNow();
float ScoreboardAlpha();
std::wstring SteelBladesRulesScript();
bool FrontendStartButton();
bool ClockRunning();
const char* CameraShotDue();
// watch.cpp (tests)
void TraceInstall();
void WatchAddress(DWORD address, bool readsToo);
// patches.cpp
void InstallSeasonYear();  // seasonyear.cpp: the game year follows the roster season
int SeasonStartYear();      // 2003 unless moved
bool InstallHook(DWORD address, const BYTE* expected, size_t expectedLen, void* target, const char* name);
void InstallFileTrace();
void InstallHdFiles();  // hdfiles.cpp: steelblades\hd\<group> replaces game files ([hd] in the ini)
bool InstallTestMute();
void InstallFrontendTools(HINSTANCE dll);
bool PatchGameImport(const char* dll, const char* function, void* replacement, void** original);
bool PatchModuleImport(HMODULE module, const char* dll, const char* function, void* replacement, void** original);
void InstallControlScaling(const char* gameDir);
void InstallUserData();
void InstallGdiTrace();
void InstallTestInstance();
void InstallNet();
void InstallAutoKey();
void InstallSoundLog();
void InstallDirectInput8(HINSTANCE dll);  // dinput8.cpp
void InstallGamepad(HINSTANCE dll);
void TestPadSet(const char* spec);
void TestPadScript(const char* file);
void InstallCrashLog();
void InstallScriptLifetime();
void LogEnvironment();  // envlog.cpp: launcher, Windows build, scaling, Wine
void LogMenuEngine(struct IHTMLDocument2* doc);  // envlog.cpp: script engine and document mode, once
void InstallScriptErrorLog();  // scripterrors.cpp: menu script errors go into the log, no dialog
void InstallTextCodePage();
void InstallHtmlTextSpacing();
int FrontendZoom();
// Front end (frontend.cpp), used by the window management in display.cpp
void FrontendCapture();
void FrontendApplyZoom(int percent);
void FrontendSetWindow(HWND game);
bool FrontendMenuVisible();
bool FrontendSkipIntro();
void FrontendRunTest();
// Steel Blades: reads the match's teams from the loading page for the fight display (fight.cpp)
void FrontendReadMatchTeams();
void StallSamplerHeartbeat(DWORD uiThread);  // frames.cpp: the window thread is alive
void InstallFrameTools(HINSTANCE dll);
void FrameStatsBeforePresent(struct IDirect3DDevice9Ex* dev);
void FrameStatsAfterPresent();
// Per-frame work counters (frames.cpp) to find stutter causes.
enum PerfCounter { PerfBufferLock, PerfBufferLockStatic, PerfTextureUpload, PerfCreateTexture, PerfCreateBuffer, PerfCreateShader, PerfDraw, PerfAudioLock, PerfCounterCount };
void PerfCount(PerfCounter c);
void PerfPrimitives(UINT n);
// STEELBLADES_LOD: every 10 s one frame's draws (shader, vertices, primitives) go to the log
extern bool g_lodSurvey;
void LodSurveyDraw(DWORD shader, UINT vertices, UINT prims);  // triangles etc. drawn, for the frames: log line
enum PerfTimer { TimeLock, TimeUpload, TimePresent, TimeDraw, PerfTimerCount };
void PerfAddTime(PerfTimer t, LONGLONG ticks);
struct PerfScope
{
    PerfTimer timer;
    LARGE_INTEGER start;
    explicit PerfScope(PerfTimer t) : timer(t) { QueryPerformanceCounter(&start); }
    ~PerfScope()
    {
        LARGE_INTEGER end;
        QueryPerformanceCounter(&end);
        PerfAddTime(timer, end.QuadPart - start.QuadPart);
    }
};
void InstallGamePatches();
void InstallJerseySlots();  // jerseyslots.cpp: up to 15 jerseys per team
void InstallTiming();
void InstallStallSampler();
void FrameCameraSample(bool changed);
void CaptureFrameTo(IDirect3DDevice9Ex* dev, const char* fileName);
bool DisplayFullscreen();
bool DisplayVsync();
double DisplayAspect();
double DisplayLabelScale(UINT height);
void DisplayPaceFrame();
void DisplayGameResolution(UINT* width, UINT* height);
void DisplaySetGameTarget(UINT width, UINT height);  // the game's picture size while its device lives, else 0
bool DisplayPresentRect(UINT targetWidth, UINT targetHeight, UINT bufferWidth, UINT bufferHeight, RECT* out);
bool DisplaySwapChainSize(HWND window, UINT* width, UINT* height);
void DisplayKeepFilled(HWND window);
void InstallDisplay(HINSTANCE dll);
void InstallPbpTrace();
void InstallPortraitTrace();  // pbptrace.cpp, tests only
#define LOG_FAIL(hr, what) do { if (FAILED(hr)) Log("FAILED %s -> %08lx", what, (unsigned long)(hr)); } while (0)

// ---- format helpers ----
bool IsDisplayFormat16(D3DFORMAT f);
UINT FormatBits(D3DFORMAT f);          // bits per pixel (DXT: per pixel equivalent)
bool IsBlockCompressed(D3DFORMAT f);
UINT SurfaceBytes(D3DFORMAT f, UINT w, UINT h);
UINT RowBytes(D3DFORMAT f, UINT w);
UINT Rows(D3DFORMAT f, UINT h);

class Device8;
class Texture8;
class CubeTexture8;
class VolumeTexture8;

// Maps Direct3D 9 objects to the wrapper that represents them, so repeated Get* calls
// return the same Direct3D 8 object (as the real runtime does).
class WrapperMap
{
public:
    void* Find(void* d3d9)
    {
        std::lock_guard<std::mutex> l(m_);
        auto it = map_.find(d3d9);
        return it == map_.end() ? nullptr : it->second;
    }
    void Add(void* d3d9, void* w) { std::lock_guard<std::mutex> l(m_); map_[d3d9] = w; }
    void Remove(void* d3d9) { std::lock_guard<std::mutex> l(m_); map_.erase(d3d9); }

private:
    std::mutex m_;
    std::unordered_map<void*, void*> map_;
};

// ---- Direct3D8 ----
class Direct3D8 final : public IDirect3D8
{
public:
    explicit Direct3D8(IDirect3D9Ex* d3d9);
    IDirect3D9Ex* D9() const { return d3d9_; }

    HRESULT __stdcall QueryInterface(REFIID riid, void** obj) override;
    ULONG __stdcall AddRef() override;
    ULONG __stdcall Release() override;
    HRESULT __stdcall RegisterSoftwareDevice(void* init) override;
    UINT __stdcall GetAdapterCount() override;
    HRESULT __stdcall GetAdapterIdentifier(UINT adapter, DWORD flags, D3DADAPTER_IDENTIFIER8* id) override;
    UINT __stdcall GetAdapterModeCount(UINT adapter) override;
    HRESULT __stdcall EnumAdapterModes(UINT adapter, UINT mode, D3DDISPLAYMODE* m) override;
    HRESULT __stdcall GetAdapterDisplayMode(UINT adapter, D3DDISPLAYMODE* m) override;
    HRESULT __stdcall CheckDeviceType(UINT adapter, D3DDEVTYPE type, D3DFORMAT display, D3DFORMAT back, BOOL windowed) override;
    HRESULT __stdcall CheckDeviceFormat(UINT adapter, D3DDEVTYPE type, D3DFORMAT adapterFmt, DWORD usage, D3DRESOURCETYPE rtype, D3DFORMAT fmt) override;
    HRESULT __stdcall CheckDeviceMultiSampleType(UINT adapter, D3DDEVTYPE type, D3DFORMAT fmt, BOOL windowed, D3DMULTISAMPLE_TYPE ms) override;
    HRESULT __stdcall CheckDepthStencilMatch(UINT adapter, D3DDEVTYPE type, D3DFORMAT adapterFmt, D3DFORMAT rtFmt, D3DFORMAT dsFmt) override;
    HRESULT __stdcall GetDeviceCaps(UINT adapter, D3DDEVTYPE type, void* caps8) override;
    HMONITOR __stdcall GetAdapterMonitor(UINT adapter) override;
    HRESULT __stdcall CreateDevice(UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS8* pp, IDirect3DDevice8** device) override;

    static void ConvertCaps(const D3DCAPS9& c9, void* caps8);

private:
    ~Direct3D8();
    void BuildModes(UINT adapter);
    std::atomic<LONG> ref_{1};
    IDirect3D9Ex* d3d9_;
    std::vector<D3DDISPLAYMODE> modes_;
    UINT modesAdapter_ = ~0u;
};

// ---- Resources ----

// Common part of all Direct3D 8 resources and surfaces: reference count, device, the
// wrapped Direct3D 9 object, and the original creation parameters the game expects back.
template <class Iface>
class Wrapper : public Iface
{
public:
    ULONG __stdcall AddRef() override { return ++ref_; }
    ULONG __stdcall Release() override
    {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    Device8* Owner() const { return device_; }

protected:
    explicit Wrapper(Device8* device) : device_(device) {}
    virtual ~Wrapper() = default;
    std::atomic<ULONG> ref_{1};
    Device8* device_;
};

class Surface8 final : public Wrapper<IDirect3DSurface8>
{
public:
    // owner/face/level: set when this surface is a level of a managed (emulated) texture.
    static Surface8* Wrap(Device8* dev, IDirect3DSurface9* s9, IDirect3DBaseTexture8* owner = nullptr, D3DPOOL reportedPool = (D3DPOOL)-1);
    IDirect3DSurface9* D9() const { return s9_; }
    IDirect3DBaseTexture8* Container() const { return owner_; }

    HRESULT __stdcall QueryInterface(REFIID riid, void** obj) override;
    HRESULT __stdcall GetDevice(IDirect3DDevice8** device) override;
    HRESULT __stdcall SetPrivateData(REFGUID guid, const void* data, DWORD size, DWORD flags) override;
    HRESULT __stdcall GetPrivateData(REFGUID guid, void* data, DWORD* size) override;
    HRESULT __stdcall FreePrivateData(REFGUID guid) override;
    HRESULT __stdcall GetContainer(REFIID riid, void** container) override;
    HRESULT __stdcall GetDesc(D3DSURFACE_DESC8* desc) override;
    HRESULT __stdcall LockRect(D3DLOCKED_RECT* lr, const RECT* rect, DWORD flags) override;
    HRESULT __stdcall UnlockRect() override;

private:
    Surface8(Device8* dev, IDirect3DSurface9* s9, IDirect3DBaseTexture8* owner, D3DPOOL reportedPool);
    ~Surface8() override;
    IDirect3DSurface9* s9_;
    IDirect3DBaseTexture8* owner_;  // not referenced: the D3D9 surface keeps its container alive
    D3DPOOL reportedPool_;
};

class Volume8 final : public Wrapper<IDirect3DVolume8>
{
public:
    static Volume8* Wrap(Device8* dev, IDirect3DVolume9* v9, IDirect3DBaseTexture8* owner, D3DPOOL reportedPool);
    HRESULT __stdcall QueryInterface(REFIID riid, void** obj) override;
    HRESULT __stdcall GetDevice(IDirect3DDevice8** device) override;
    HRESULT __stdcall SetPrivateData(REFGUID guid, const void* data, DWORD size, DWORD flags) override;
    HRESULT __stdcall GetPrivateData(REFGUID guid, void* data, DWORD* size) override;
    HRESULT __stdcall FreePrivateData(REFGUID guid) override;
    HRESULT __stdcall GetContainer(REFIID riid, void** container) override;
    HRESULT __stdcall GetDesc(D3DVOLUME_DESC8* desc) override;
    HRESULT __stdcall LockBox(D3DLOCKED_BOX* lb, const D3DBOX* box, DWORD flags) override;
    HRESULT __stdcall UnlockBox() override;

private:
    Volume8(Device8* dev, IDirect3DVolume9* v9, IDirect3DBaseTexture8* owner, D3DPOOL reportedPool);
    ~Volume8() override;
    IDirect3DVolume9* v9_;
    IDirect3DBaseTexture8* owner_;
    D3DPOOL reportedPool_;
};

// Textures. D3DPOOL_MANAGED does not exist on a Direct3D 9Ex device, so managed textures
// are emulated: the game reads and writes a system-memory copy ("shadow"), and every unlock
// uploads the changed region into the default-pool texture used for drawing.
template <class Iface, class Tex9>
class TextureBase : public Wrapper<Iface>
{
public:
    Tex9* Gpu() const { return gpu_; }
    Tex9* Cpu() const { return shadow_ ? shadow_ : gpu_; }  // what the game locks
    IDirect3DBaseTexture9* GpuBase() const { return gpu_; }
    bool Managed() const { return shadow_ != nullptr; }
    D3DPOOL ReportedPool() const { return pool_; }
    // Managed textures: the game writes the system-memory copy; MarkDirty records that, and
    // Flush copies every level to video memory before the texture is drawn with.
    void MarkDirty() { dirty_ = shadow_ != nullptr; }
    void Flush();

    HRESULT __stdcall GetDevice(IDirect3DDevice8** device) override;
    HRESULT __stdcall SetPrivateData(REFGUID guid, const void* data, DWORD size, DWORD flags) override { return gpu_->SetPrivateData(guid, data, size, flags); }
    HRESULT __stdcall GetPrivateData(REFGUID guid, void* data, DWORD* size) override { return gpu_->GetPrivateData(guid, data, size); }
    HRESULT __stdcall FreePrivateData(REFGUID guid) override { return gpu_->FreePrivateData(guid); }
    DWORD __stdcall SetPriority(DWORD p) override { DWORD old = priority_; priority_ = p; return old; }
    DWORD __stdcall GetPriority() override { return priority_; }
    void __stdcall PreLoad() override { Flush(); }
    DWORD __stdcall SetLOD(DWORD lod) override { DWORD old = lod_; lod_ = lod; return old; }
    DWORD __stdcall GetLOD() override { return lod_; }
    DWORD __stdcall GetLevelCount() override { return gpu_->GetLevelCount(); }

protected:
    TextureBase(Device8* dev, Tex9* gpu, Tex9* shadow, D3DPOOL pool, DWORD usage);
    ~TextureBase() override;
    Tex9* gpu_;
    Tex9* shadow_;
    D3DPOOL pool_;
    DWORD usage_;
    DWORD priority_ = 0, lod_ = 0;
    bool dirty_ = false;
};

class Texture8 final : public TextureBase<IDirect3DTexture8, IDirect3DTexture9>
{
public:
    Texture8(Device8* dev, IDirect3DTexture9* gpu, IDirect3DTexture9* shadow, D3DPOOL pool, DWORD usage)
        : TextureBase(dev, gpu, shadow, pool, usage) {}
    HRESULT __stdcall QueryInterface(REFIID riid, void** obj) override;
    D3DRESOURCETYPE __stdcall GetType() override { return D3DRTYPE_TEXTURE; }
    HRESULT __stdcall GetLevelDesc(UINT level, D3DSURFACE_DESC8* desc) override;
    HRESULT __stdcall GetSurfaceLevel(UINT level, IDirect3DSurface8** surface) override;
    HRESULT __stdcall LockRect(UINT level, D3DLOCKED_RECT* lr, const RECT* rect, DWORD flags) override;
    HRESULT __stdcall UnlockRect(UINT level) override;
    HRESULT __stdcall AddDirtyRect(const RECT* rect) override;
};

class CubeTexture8 final : public TextureBase<IDirect3DCubeTexture8, IDirect3DCubeTexture9>
{
public:
    CubeTexture8(Device8* dev, IDirect3DCubeTexture9* gpu, IDirect3DCubeTexture9* shadow, D3DPOOL pool, DWORD usage)
        : TextureBase(dev, gpu, shadow, pool, usage) {}
    HRESULT __stdcall QueryInterface(REFIID riid, void** obj) override;
    D3DRESOURCETYPE __stdcall GetType() override { return D3DRTYPE_CUBETEXTURE; }
    HRESULT __stdcall GetLevelDesc(UINT level, D3DSURFACE_DESC8* desc) override;
    HRESULT __stdcall GetCubeMapSurface(D3DCUBEMAP_FACES face, UINT level, IDirect3DSurface8** surface) override;
    HRESULT __stdcall LockRect(D3DCUBEMAP_FACES face, UINT level, D3DLOCKED_RECT* lr, const RECT* rect, DWORD flags) override;
    HRESULT __stdcall UnlockRect(D3DCUBEMAP_FACES face, UINT level) override;
    HRESULT __stdcall AddDirtyRect(D3DCUBEMAP_FACES face, const RECT* rect) override;
};

class VolumeTexture8 final : public TextureBase<IDirect3DVolumeTexture8, IDirect3DVolumeTexture9>
{
public:
    VolumeTexture8(Device8* dev, IDirect3DVolumeTexture9* gpu, IDirect3DVolumeTexture9* shadow, D3DPOOL pool, DWORD usage)
        : TextureBase(dev, gpu, shadow, pool, usage) {}
    HRESULT __stdcall QueryInterface(REFIID riid, void** obj) override;
    D3DRESOURCETYPE __stdcall GetType() override { return D3DRTYPE_VOLUMETEXTURE; }
    HRESULT __stdcall GetLevelDesc(UINT level, D3DVOLUME_DESC8* desc) override;
    HRESULT __stdcall GetVolumeLevel(UINT level, IDirect3DVolume8** volume) override;
    HRESULT __stdcall LockBox(UINT level, D3DLOCKED_BOX* lb, const D3DBOX* box, DWORD flags) override;
    HRESULT __stdcall UnlockBox(UINT level) override;
    HRESULT __stdcall AddDirtyBox(const D3DBOX* box) override;
};

// Direct3D 9 texture behind any Direct3D 8 base texture (for drawing), or the lockable
// copy (for copies and updates).
IDirect3DBaseTexture9* GpuTexture(IDirect3DBaseTexture8* t);
IDirect3DBaseTexture9* CpuTexture(IDirect3DBaseTexture8* t);
void MarkTextureDirty(IDirect3DBaseTexture8* t);
void FlushTexture(IDirect3DBaseTexture8* t);

template <class Iface, class Buf9, class Desc>
class BufferBase : public Wrapper<Iface>
{
public:
    Buf9* D9() const { return b9_; }
    HRESULT __stdcall GetDevice(IDirect3DDevice8** device) override;
    HRESULT __stdcall SetPrivateData(REFGUID guid, const void* data, DWORD size, DWORD flags) override { return b9_->SetPrivateData(guid, data, size, flags); }
    HRESULT __stdcall GetPrivateData(REFGUID guid, void* data, DWORD* size) override { return b9_->GetPrivateData(guid, data, size); }
    HRESULT __stdcall FreePrivateData(REFGUID guid) override { return b9_->FreePrivateData(guid); }
    DWORD __stdcall SetPriority(DWORD p) override { DWORD old = priority_; priority_ = p; return old; }
    DWORD __stdcall GetPriority() override { return priority_; }
    void __stdcall PreLoad() override {}
    HRESULT __stdcall Lock(UINT offset, UINT size, BYTE** data, DWORD flags) override;
    HRESULT __stdcall Unlock() override { return b9_->Unlock(); }
    HRESULT __stdcall GetDesc(Desc* desc) override
    {
        HRESULT hr = b9_->GetDesc(desc);
        if (SUCCEEDED(hr)) { desc->Pool = pool_; desc->Usage = usage_; }
        return hr;
    }

protected:
    BufferBase(Device8* dev, Buf9* b9, D3DPOOL pool, DWORD usage) : Wrapper<Iface>(dev), b9_(b9), pool_(pool), usage_(usage) {}
    ~BufferBase() override { b9_->Release(); }
    Buf9* b9_;
    D3DPOOL pool_;
    DWORD usage_;
    DWORD priority_ = 0;
};

class VertexBuffer8 final : public BufferBase<IDirect3DVertexBuffer8, IDirect3DVertexBuffer9, D3DVERTEXBUFFER_DESC>
{
public:
    VertexBuffer8(Device8* dev, IDirect3DVertexBuffer9* b9, D3DPOOL pool, DWORD usage) : BufferBase(dev, b9, pool, usage) {}
    HRESULT __stdcall QueryInterface(REFIID riid, void** obj) override;
    D3DRESOURCETYPE __stdcall GetType() override { return D3DRTYPE_VERTEXBUFFER; }
};

class IndexBuffer8 final : public BufferBase<IDirect3DIndexBuffer8, IDirect3DIndexBuffer9, D3DINDEXBUFFER_DESC>
{
public:
    IndexBuffer8(Device8* dev, IDirect3DIndexBuffer9* b9, D3DPOOL pool, DWORD usage) : BufferBase(dev, b9, pool, usage) {}
    HRESULT __stdcall QueryInterface(REFIID riid, void** obj) override;
    D3DRESOURCETYPE __stdcall GetType() override { return D3DRTYPE_INDEXBUFFER; }
};

class SwapChain8 final : public IDirect3DSwapChain8
{
public:
    SwapChain8(Device8* dev, IDirect3DSwapChain9* sc9) : device_(dev), sc9_(sc9) {}
    HRESULT __stdcall QueryInterface(REFIID riid, void** obj) override;
    ULONG __stdcall AddRef() override { return ++ref_; }
    ULONG __stdcall Release() override;
    HRESULT __stdcall Present(const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty) override;
    HRESULT __stdcall GetBackBuffer(UINT index, D3DBACKBUFFER_TYPE type, IDirect3DSurface8** surface) override;

private:
    std::atomic<ULONG> ref_{1};
    Device8* device_;
    IDirect3DSwapChain9* sc9_;
};

// ---- Shaders (shaders8.cpp) ----
struct VertexShader8
{
    std::vector<DWORD> declaration;   // original Direct3D 8 tokens
    std::vector<DWORD> function;      // original Direct3D 8 byte code (empty: fixed function)
    IDirect3DVertexDeclaration9* decl9 = nullptr;
    IDirect3DVertexShader9* vs9 = nullptr;
    std::vector<std::pair<DWORD, std::vector<float>>> constants;  // D3DVSD_CONST blocks
    int id = 0;  // creation number (matches STEELBLADES_DUMP_SHADERS file names)
};

struct PixelShader8
{
    std::vector<DWORD> function;
    IDirect3DPixelShader9* ps9 = nullptr;
    int id = 0;
};

HRESULT BuildVertexShader(IDirect3DDevice9* dev, const DWORD* decl, const DWORD* function, VertexShader8& out);
HRESULT BuildPixelShader(IDirect3DDevice9* dev, const DWORD* function, PixelShader8& out);
size_t TokenCount(const DWORD* tokens, bool isDeclaration);

// ---- Device ----
class Device8 final : public IDirect3DDevice8
{
public:
    Device8(Direct3D8* d3d, IDirect3DDevice9Ex* dev9, const D3DPRESENT_PARAMETERS8& requested, bool fakeFullscreen);
    IDirect3DDevice9Ex* D9() const { return dev9_; }
    WrapperMap& Surfaces() { return surfaces_; }
    WrapperMap& Volumes() { return volumes_; }

#include "device8_methods.inl"

private:
    ~Device8();
    void ApplyFakeFullscreen(const D3DPRESENT_PARAMETERS8& pp);
    HRESULT CreateGameTargets(const D3DPRESENT_PARAMETERS8& pp);
    void ReleaseGameTargets();
    IDirect3DSurface9* gameTarget_ = nullptr;  // fake fullscreen: what the game sees as back buffer
    IDirect3DSurface9* gameDepth_ = nullptr;   // and as automatic depth buffer
    std::atomic<ULONG> ref_{1};
    Direct3D8* d3d_;
    IDirect3DDevice9Ex* dev9_;
    WrapperMap surfaces_, volumes_;

    bool fakeFullscreen_;
    D3DDISPLAYMODE fakeMode_ = {};
    HWND presentWindow_ = nullptr;  // window the swap chain presents to

    IDirect3DBaseTexture8* textures_[8] = {};
    IDirect3DVertexBuffer8* streams_[16] = {};
    UINT strides_[16] = {};
    IDirect3DIndexBuffer8* indices_ = nullptr;
    UINT baseVertexIndex_ = 0;

    DWORD vertexShader_ = 0;
    DWORD pixelShader_ = 0;
    bool DiagnoseDraw();
    void FlushBoundTextures();
    void DescribeOrthoDraw(const char* api, const void* data, UINT stride, UINT count);
    bool orthoActive_ = false;
    D3DMATRIX gameProjection_ = {};
    // -1: device holds the game's projection; 0: game's ortho; 1: centred ortho; 2/3: centred, moved
    // to the picture's left/right edge (match overlays in the top corners)
    int hudApplied_ = -1;
    bool worldIdentity_ = true;  // D3DTS_WORLD as the game set it is the identity (2D overlays)
    HRESULT ApplyHudProjection(int mode);
    int HudCorner(float minX, float maxX, float minY, float maxY) const;
    void PrepareHudDraw(const void* data, UINT stride, UINT count);
    const void* CentreLayerText(const void* data, UINT first, UINT count, UINT stride);
    // Player name labels in the 3D scene and the skill icons drawn right after them.
    const void* SceneLabel(const void* data, UINT first, UINT count, UINT stride);
    const void* FadeScoreboard(const void* data, UINT first, UINT count, UINT stride);
    std::vector<BYTE> fadeCopy_;
    bool iconDraw_ = false;           // this draw is such an icon
    bool labelOpen_ = false;          // the last draw was a name label or one of its icons
    float labelX_ = 0, labelY_ = 0;   // anchor of that label in pixels (centre x, top y)
    float labelScale_ = 1;
    std::vector<BYTE> labelCopy_;
    DWORD cameraHash_ = 0, lastCameraHash_ = 0;
    bool cameraTaken_ = false;
    int diagSkip_ = 0x7FFFFFFF, diagCaptured_ = 0x7FFFFFFF;
    std::mutex shaderLock_;
    std::unordered_map<DWORD, VertexShader8*> vertexShaders_;
    std::unordered_map<DWORD, PixelShader8*> pixelShaders_;
    DWORD nextShaderId_ = 1;

    // Direct3D 8 states that no longer exist in Direct3D 9
    DWORD linePattern_ = 0, zVisible_ = 0, edgeAntialias_ = 0, zBias_ = 0, softwareVP_ = 0, patchSegments_ = 0;
};

D3DPRESENT_PARAMETERS ConvertPresentParameters(const D3DPRESENT_PARAMETERS8& pp, D3DFORMAT desktopFormat, bool* fakeFullscreen);
void ToFlipModel(D3DPRESENT_PARAMETERS& p, HWND window);
