// Direct3D 8 interfaces, declared from the public DirectX 8.1 documentation.
// Method order is the binary contract with the game: do not reorder.
#pragma once
#include <windows.h>
#include <d3d9.h>

#define D8 virtual HRESULT __stdcall
#define D8U virtual ULONG __stdcall

// ---- Direct3D 8 structures that differ from Direct3D 9 ----

struct D3DADAPTER_IDENTIFIER8
{
    char Driver[512];
    char Description[512];
    LARGE_INTEGER DriverVersion;
    DWORD VendorId, DeviceId, SubSysId, Revision;
    GUID DeviceIdentifier;
    DWORD WHQLLevel;
};

struct D3DPRESENT_PARAMETERS8
{
    UINT BackBufferWidth, BackBufferHeight;
    D3DFORMAT BackBufferFormat;
    UINT BackBufferCount;
    D3DMULTISAMPLE_TYPE MultiSampleType;
    DWORD SwapEffect;  // 1 DISCARD, 2 FLIP, 3 COPY, 4 COPY_VSYNC
    HWND hDeviceWindow;
    BOOL Windowed;
    BOOL EnableAutoDepthStencil;
    D3DFORMAT AutoDepthStencilFormat;
    DWORD Flags;
    UINT FullScreen_RefreshRateInHz;
    UINT FullScreen_PresentationInterval;
};

struct D3DSURFACE_DESC8
{
    D3DFORMAT Format;
    D3DRESOURCETYPE Type;
    DWORD Usage;
    D3DPOOL Pool;
    UINT Size;
    D3DMULTISAMPLE_TYPE MultiSampleType;
    UINT Width, Height;
};

struct D3DVOLUME_DESC8
{
    D3DFORMAT Format;
    D3DRESOURCETYPE Type;
    DWORD Usage;
    D3DPOOL Pool;
    UINT Size;
    UINT Width, Height, Depth;
};

// D3DCAPS8 is the first 212 bytes of D3DCAPS9 (up to PixelShader1xMaxValue).
constexpr size_t D3DCAPS8_SIZE = 212;

// ---- Interfaces ----

struct IDirect3D8;
struct IDirect3DDevice8;
struct IDirect3DSurface8;
struct IDirect3DVolume8;
struct IDirect3DSwapChain8;
struct IDirect3DBaseTexture8;
struct IDirect3DVertexBuffer8;
struct IDirect3DIndexBuffer8;

struct IDirect3D8 : IUnknown
{
    D8 RegisterSoftwareDevice(void* init) = 0;
    virtual UINT __stdcall GetAdapterCount() = 0;
    D8 GetAdapterIdentifier(UINT adapter, DWORD flags, D3DADAPTER_IDENTIFIER8* id) = 0;
    virtual UINT __stdcall GetAdapterModeCount(UINT adapter) = 0;
    D8 EnumAdapterModes(UINT adapter, UINT mode, D3DDISPLAYMODE* m) = 0;
    D8 GetAdapterDisplayMode(UINT adapter, D3DDISPLAYMODE* m) = 0;
    D8 CheckDeviceType(UINT adapter, D3DDEVTYPE type, D3DFORMAT display, D3DFORMAT back, BOOL windowed) = 0;
    D8 CheckDeviceFormat(UINT adapter, D3DDEVTYPE type, D3DFORMAT adapterFmt, DWORD usage, D3DRESOURCETYPE rtype, D3DFORMAT fmt) = 0;
    D8 CheckDeviceMultiSampleType(UINT adapter, D3DDEVTYPE type, D3DFORMAT fmt, BOOL windowed, D3DMULTISAMPLE_TYPE ms) = 0;
    D8 CheckDepthStencilMatch(UINT adapter, D3DDEVTYPE type, D3DFORMAT adapterFmt, D3DFORMAT rtFmt, D3DFORMAT dsFmt) = 0;
    D8 GetDeviceCaps(UINT adapter, D3DDEVTYPE type, void* caps8) = 0;
    virtual HMONITOR __stdcall GetAdapterMonitor(UINT adapter) = 0;
    D8 CreateDevice(UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS8* pp, IDirect3DDevice8** device) = 0;
};

struct IDirect3DResource8 : IUnknown
{
    D8 GetDevice(IDirect3DDevice8** device) = 0;
    D8 SetPrivateData(REFGUID guid, const void* data, DWORD size, DWORD flags) = 0;
    D8 GetPrivateData(REFGUID guid, void* data, DWORD* size) = 0;
    D8 FreePrivateData(REFGUID guid) = 0;
    virtual DWORD __stdcall SetPriority(DWORD p) = 0;
    virtual DWORD __stdcall GetPriority() = 0;
    virtual void __stdcall PreLoad() = 0;
    virtual D3DRESOURCETYPE __stdcall GetType() = 0;
};

struct IDirect3DBaseTexture8 : IDirect3DResource8
{
    virtual DWORD __stdcall SetLOD(DWORD lod) = 0;
    virtual DWORD __stdcall GetLOD() = 0;
    virtual DWORD __stdcall GetLevelCount() = 0;
};

struct IDirect3DTexture8 : IDirect3DBaseTexture8
{
    D8 GetLevelDesc(UINT level, D3DSURFACE_DESC8* desc) = 0;
    D8 GetSurfaceLevel(UINT level, IDirect3DSurface8** surface) = 0;
    D8 LockRect(UINT level, D3DLOCKED_RECT* lr, const RECT* rect, DWORD flags) = 0;
    D8 UnlockRect(UINT level) = 0;
    D8 AddDirtyRect(const RECT* rect) = 0;
};

struct IDirect3DCubeTexture8 : IDirect3DBaseTexture8
{
    D8 GetLevelDesc(UINT level, D3DSURFACE_DESC8* desc) = 0;
    D8 GetCubeMapSurface(D3DCUBEMAP_FACES face, UINT level, IDirect3DSurface8** surface) = 0;
    D8 LockRect(D3DCUBEMAP_FACES face, UINT level, D3DLOCKED_RECT* lr, const RECT* rect, DWORD flags) = 0;
    D8 UnlockRect(D3DCUBEMAP_FACES face, UINT level) = 0;
    D8 AddDirtyRect(D3DCUBEMAP_FACES face, const RECT* rect) = 0;
};

struct IDirect3DVolumeTexture8 : IDirect3DBaseTexture8
{
    D8 GetLevelDesc(UINT level, D3DVOLUME_DESC8* desc) = 0;
    D8 GetVolumeLevel(UINT level, IDirect3DVolume8** volume) = 0;
    D8 LockBox(UINT level, D3DLOCKED_BOX* lb, const D3DBOX* box, DWORD flags) = 0;
    D8 UnlockBox(UINT level) = 0;
    D8 AddDirtyBox(const D3DBOX* box) = 0;
};

struct IDirect3DVertexBuffer8 : IDirect3DResource8
{
    D8 Lock(UINT offset, UINT size, BYTE** data, DWORD flags) = 0;
    D8 Unlock() = 0;
    D8 GetDesc(D3DVERTEXBUFFER_DESC* desc) = 0;
};

struct IDirect3DIndexBuffer8 : IDirect3DResource8
{
    D8 Lock(UINT offset, UINT size, BYTE** data, DWORD flags) = 0;
    D8 Unlock() = 0;
    D8 GetDesc(D3DINDEXBUFFER_DESC* desc) = 0;
};

struct IDirect3DSurface8 : IUnknown
{
    D8 GetDevice(IDirect3DDevice8** device) = 0;
    D8 SetPrivateData(REFGUID guid, const void* data, DWORD size, DWORD flags) = 0;
    D8 GetPrivateData(REFGUID guid, void* data, DWORD* size) = 0;
    D8 FreePrivateData(REFGUID guid) = 0;
    D8 GetContainer(REFIID riid, void** container) = 0;
    D8 GetDesc(D3DSURFACE_DESC8* desc) = 0;
    D8 LockRect(D3DLOCKED_RECT* lr, const RECT* rect, DWORD flags) = 0;
    D8 UnlockRect() = 0;
};

struct IDirect3DVolume8 : IUnknown
{
    D8 GetDevice(IDirect3DDevice8** device) = 0;
    D8 SetPrivateData(REFGUID guid, const void* data, DWORD size, DWORD flags) = 0;
    D8 GetPrivateData(REFGUID guid, void* data, DWORD* size) = 0;
    D8 FreePrivateData(REFGUID guid) = 0;
    D8 GetContainer(REFIID riid, void** container) = 0;
    D8 GetDesc(D3DVOLUME_DESC8* desc) = 0;
    D8 LockBox(D3DLOCKED_BOX* lb, const D3DBOX* box, DWORD flags) = 0;
    D8 UnlockBox() = 0;
};

struct IDirect3DSwapChain8 : IUnknown
{
    D8 Present(const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty) = 0;
    D8 GetBackBuffer(UINT index, D3DBACKBUFFER_TYPE type, IDirect3DSurface8** surface) = 0;
};

struct IDirect3DDevice8 : IUnknown
{
    D8 TestCooperativeLevel() = 0;                                                         // 3
    virtual UINT __stdcall GetAvailableTextureMem() = 0;
    D8 ResourceManagerDiscardBytes(DWORD bytes) = 0;
    D8 GetDirect3D(IDirect3D8** d3d) = 0;
    D8 GetDeviceCaps(void* caps8) = 0;
    D8 GetDisplayMode(D3DDISPLAYMODE* mode) = 0;
    D8 GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* params) = 0;
    D8 SetCursorProperties(UINT x, UINT y, IDirect3DSurface8* bitmap) = 0;                 // 10
    virtual void __stdcall SetCursorPosition(UINT x, UINT y, DWORD flags) = 0;
    virtual BOOL __stdcall ShowCursor(BOOL show) = 0;
    D8 CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS8* pp, IDirect3DSwapChain8** sc) = 0;
    D8 Reset(D3DPRESENT_PARAMETERS8* pp) = 0;
    D8 Present(const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty) = 0;       // 15
    D8 GetBackBuffer(UINT index, D3DBACKBUFFER_TYPE type, IDirect3DSurface8** surface) = 0;
    D8 GetRasterStatus(D3DRASTER_STATUS* status) = 0;
    virtual void __stdcall SetGammaRamp(DWORD flags, const D3DGAMMARAMP* ramp) = 0;
    virtual void __stdcall GetGammaRamp(D3DGAMMARAMP* ramp) = 0;
    D8 CreateTexture(UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DTexture8** tex) = 0;  // 20
    D8 CreateVolumeTexture(UINT w, UINT h, UINT d, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DVolumeTexture8** tex) = 0;
    D8 CreateCubeTexture(UINT edge, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DCubeTexture8** tex) = 0;
    D8 CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer8** vb) = 0;
    D8 CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DIndexBuffer8** ib) = 0;
    D8 CreateRenderTarget(UINT w, UINT h, D3DFORMAT fmt, D3DMULTISAMPLE_TYPE ms, BOOL lockable, IDirect3DSurface8** s) = 0;  // 25
    D8 CreateDepthStencilSurface(UINT w, UINT h, D3DFORMAT fmt, D3DMULTISAMPLE_TYPE ms, IDirect3DSurface8** s) = 0;
    D8 CreateImageSurface(UINT w, UINT h, D3DFORMAT fmt, IDirect3DSurface8** s) = 0;
    D8 CopyRects(IDirect3DSurface8* src, const RECT* srcRects, UINT count, IDirect3DSurface8* dst, const POINT* dstPoints) = 0;
    D8 UpdateTexture(IDirect3DBaseTexture8* src, IDirect3DBaseTexture8* dst) = 0;
    D8 GetFrontBuffer(IDirect3DSurface8* dest) = 0;                                       // 30
    D8 SetRenderTarget(IDirect3DSurface8* rt, IDirect3DSurface8* ds) = 0;
    D8 GetRenderTarget(IDirect3DSurface8** rt) = 0;
    D8 GetDepthStencilSurface(IDirect3DSurface8** ds) = 0;
    D8 BeginScene() = 0;
    D8 EndScene() = 0;                                                                    // 35
    D8 Clear(DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) = 0;
    D8 SetTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX* m) = 0;
    D8 GetTransform(D3DTRANSFORMSTATETYPE state, D3DMATRIX* m) = 0;
    D8 MultiplyTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX* m) = 0;
    D8 SetViewport(const D3DVIEWPORT9* vp) = 0;                                           // 40
    D8 GetViewport(D3DVIEWPORT9* vp) = 0;
    D8 SetMaterial(const D3DMATERIAL9* m) = 0;
    D8 GetMaterial(D3DMATERIAL9* m) = 0;
    D8 SetLight(DWORD index, const D3DLIGHT9* light) = 0;
    D8 GetLight(DWORD index, D3DLIGHT9* light) = 0;                                       // 45
    D8 LightEnable(DWORD index, BOOL enable) = 0;
    D8 GetLightEnable(DWORD index, BOOL* enable) = 0;
    D8 SetClipPlane(DWORD index, const float* plane) = 0;
    D8 GetClipPlane(DWORD index, float* plane) = 0;
    D8 SetRenderState(D3DRENDERSTATETYPE state, DWORD value) = 0;                          // 50
    D8 GetRenderState(D3DRENDERSTATETYPE state, DWORD* value) = 0;
    D8 BeginStateBlock() = 0;
    D8 EndStateBlock(DWORD* token) = 0;
    D8 ApplyStateBlock(DWORD token) = 0;
    D8 CaptureStateBlock(DWORD token) = 0;                                                // 55
    D8 DeleteStateBlock(DWORD token) = 0;
    D8 CreateStateBlock(D3DSTATEBLOCKTYPE type, DWORD* token) = 0;
    D8 SetClipStatus(const D3DCLIPSTATUS9* status) = 0;
    D8 GetClipStatus(D3DCLIPSTATUS9* status) = 0;
    D8 GetTexture(DWORD stage, IDirect3DBaseTexture8** tex) = 0;                           // 60
    D8 SetTexture(DWORD stage, IDirect3DBaseTexture8* tex) = 0;
    D8 GetTextureStageState(DWORD stage, DWORD type, DWORD* value) = 0;
    D8 SetTextureStageState(DWORD stage, DWORD type, DWORD value) = 0;
    D8 ValidateDevice(DWORD* passes) = 0;
    D8 GetInfo(DWORD id, void* data, DWORD size) = 0;                                     // 65
    D8 SetPaletteEntries(UINT palette, const PALETTEENTRY* entries) = 0;
    D8 GetPaletteEntries(UINT palette, PALETTEENTRY* entries) = 0;
    D8 SetCurrentTexturePalette(UINT palette) = 0;
    D8 GetCurrentTexturePalette(UINT* palette) = 0;
    D8 DrawPrimitive(D3DPRIMITIVETYPE type, UINT start, UINT count) = 0;                    // 70
    D8 DrawIndexedPrimitive(D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT startIndex, UINT count) = 0;
    D8 DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT count, const void* data, UINT stride) = 0;
    D8 DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT count, const void* indices, D3DFORMAT indexFmt, const void* data, UINT stride) = 0;
    D8 ProcessVertices(UINT srcStart, UINT destIndex, UINT count, IDirect3DVertexBuffer8* dest, DWORD flags) = 0;
    D8 CreateVertexShader(const DWORD* decl, const DWORD* function, DWORD* handle, DWORD usage) = 0;  // 75
    D8 SetVertexShader(DWORD handle) = 0;
    D8 GetVertexShader(DWORD* handle) = 0;
    D8 DeleteVertexShader(DWORD handle) = 0;
    D8 SetVertexShaderConstant(DWORD reg, const void* data, DWORD count) = 0;
    D8 GetVertexShaderConstant(DWORD reg, void* data, DWORD count) = 0;                    // 80
    D8 GetVertexShaderDeclaration(DWORD handle, void* data, DWORD* size) = 0;
    D8 GetVertexShaderFunction(DWORD handle, void* data, DWORD* size) = 0;
    D8 SetStreamSource(UINT stream, IDirect3DVertexBuffer8* vb, UINT stride) = 0;
    D8 GetStreamSource(UINT stream, IDirect3DVertexBuffer8** vb, UINT* stride) = 0;
    D8 SetIndices(IDirect3DIndexBuffer8* ib, UINT baseVertex) = 0;                         // 85
    D8 GetIndices(IDirect3DIndexBuffer8** ib, UINT* baseVertex) = 0;
    D8 CreatePixelShader(const DWORD* function, DWORD* handle) = 0;
    D8 SetPixelShader(DWORD handle) = 0;
    D8 GetPixelShader(DWORD* handle) = 0;
    D8 DeletePixelShader(DWORD handle) = 0;                                               // 90
    D8 SetPixelShaderConstant(DWORD reg, const void* data, DWORD count) = 0;
    D8 GetPixelShaderConstant(DWORD reg, void* data, DWORD count) = 0;
    D8 GetPixelShaderFunction(DWORD handle, void* data, DWORD* size) = 0;
    D8 DrawRectPatch(UINT handle, const float* segs, const D3DRECTPATCH_INFO* info) = 0;
    D8 DrawTriPatch(UINT handle, const float* segs, const D3DTRIPATCH_INFO* info) = 0;      // 95
    D8 DeletePatch(UINT handle) = 0;
};

// Interface ids (IDirect3DTexture8 / IDirect3DBaseTexture8 verified against nhl2004.exe).
DEFINE_GUID(IID_IDirect3D8, 0x1dd9e8da, 0x1c77, 0x4d40, 0xb0, 0xcf, 0x98, 0xfe, 0xfd, 0xff, 0x95, 0x12);
DEFINE_GUID(IID_IDirect3DDevice8, 0x7385e5df, 0x8fe8, 0x41d5, 0x86, 0xb6, 0xd7, 0xb4, 0x85, 0x47, 0xb6, 0xcf);
DEFINE_GUID(IID_IDirect3DResource8, 0x1b36bb7b, 0x09b7, 0x410a, 0xb4, 0x45, 0x7d, 0x14, 0x30, 0xd7, 0xb3, 0x3f);
DEFINE_GUID(IID_IDirect3DBaseTexture8, 0xb4211cfa, 0x51b9, 0x4a9f, 0xab, 0x78, 0xdb, 0x99, 0xb2, 0xbb, 0x67, 0x8e);
DEFINE_GUID(IID_IDirect3DTexture8, 0xe4cdd575, 0x2866, 0x4f01, 0xb1, 0x2e, 0x7e, 0xec, 0xe1, 0xec, 0x93, 0x58);
DEFINE_GUID(IID_IDirect3DCubeTexture8, 0x3ee5b968, 0x2aca, 0x4c34, 0x8b, 0xb5, 0x7e, 0x0c, 0x3d, 0x19, 0xb7, 0x50);
DEFINE_GUID(IID_IDirect3DVolumeTexture8, 0x4b8aaafa, 0x140f, 0x42ba, 0x91, 0x31, 0x59, 0x7e, 0xaf, 0xaa, 0x2e, 0xad);
DEFINE_GUID(IID_IDirect3DVertexBuffer8, 0x8aeeeac7, 0x05f9, 0x44d4, 0xb5, 0x91, 0x00, 0x0b, 0x0d, 0xf1, 0xcb, 0x95);
DEFINE_GUID(IID_IDirect3DIndexBuffer8, 0x0e689c9a, 0x053d, 0x44a0, 0x9d, 0x92, 0xdb, 0x0e, 0x3d, 0x75, 0x0f, 0x86);
DEFINE_GUID(IID_IDirect3DSurface8, 0xb96eebca, 0xb326, 0x4ea5, 0x88, 0x2f, 0x2f, 0xf5, 0xba, 0xe0, 0x21, 0xdd);
DEFINE_GUID(IID_IDirect3DVolume8, 0xbd7349f5, 0x14f1, 0x42e4, 0x9c, 0x79, 0x97, 0x23, 0x80, 0xdb, 0x40, 0xc0);
DEFINE_GUID(IID_IDirect3DSwapChain8, 0x928c088b, 0x76b9, 0x4c6b, 0xa5, 0x36, 0xa5, 0x90, 0x85, 0x38, 0x76, 0xcd);
