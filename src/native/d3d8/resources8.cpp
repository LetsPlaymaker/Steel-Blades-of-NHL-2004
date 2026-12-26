// Steel Blades d3d8.dll: surfaces, volumes, textures, buffers and swap chains.
#include "d3d8impl.h"
#include <intrin.h>

static HRESULT ReturnDevice(Device8* dev, IDirect3DDevice8** out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out = dev;
    dev->AddRef();
    return D3D_OK;
}

template <class T>
static HRESULT ReturnSelf(T* self, REFIID riid, void** obj, std::initializer_list<const IID*> ids)
{
    if (!obj) return E_POINTER;
    for (const IID* id : ids)
        if (riid == *id)
        {
            *obj = self;
            self->AddRef();
            return S_OK;
        }
    *obj = nullptr;
    return E_NOINTERFACE;
}

// STEELBLADES_PROFILE=11: locks and copies of big 16-bit textures (the match loading picture).
static bool TraceBig16()
{
    static int on = -1;
    if (on < 0)
    {
        char v[8] = {};
        on = GetEnvironmentVariableA("STEELBLADES_PROFILE", v, sizeof v) && atoi(v) == 11;
    }
    return on == 1;
}

static void DumpSurface16(IDirect3DSurface9* s, const char* name)
{
    D3DSURFACE_DESC d;
    s->GetDesc(&d);
    D3DLOCKED_RECT lr;
    if (FAILED(s->LockRect(&lr, nullptr, D3DLOCK_READONLY))) return;
    char path[MAX_PATH];
    GetModuleFileNameA(GetModuleHandleA("d3d8.dll"), path, MAX_PATH);
    if (char* e = strrchr(path, '\\')) e[1] = 0;
    strcat_s(path, name);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") == 0 && f)
    {
        BITMAPFILEHEADER fh = {};
        BITMAPINFOHEADER ih = {};
        ih.biSize = sizeof ih;
        ih.biWidth = d.Width;
        ih.biHeight = -static_cast<LONG>(d.Height);
        ih.biPlanes = 1;
        ih.biBitCount = 24;
        UINT row = (d.Width * 3 + 3) & ~3u;
        fh.bfType = 0x4d42;
        fh.bfOffBits = sizeof fh + sizeof ih;
        fh.bfSize = fh.bfOffBits + row * d.Height;
        fwrite(&fh, sizeof fh, 1, f);
        fwrite(&ih, sizeof ih, 1, f);
        std::vector<BYTE> line(row);
        for (UINT y = 0; y < d.Height; y++)
        {
            const WORD* src = reinterpret_cast<const WORD*>(static_cast<const BYTE*>(lr.pBits) + y * lr.Pitch);
            for (UINT x = 0; x < d.Width; x++)
            {
                WORD v = src[x];
                BYTE r, g, b;
                if (d.Format == D3DFMT_R5G6B5) { r = (v >> 11) << 3; g = ((v >> 5) & 63) << 2; b = (v & 31) << 3; }
                else { r = ((v >> 10) & 31) << 3; g = ((v >> 5) & 31) << 3; b = (v & 31) << 3; }
                line[x * 3] = b; line[x * 3 + 1] = g; line[x * 3 + 2] = r;
            }
            fwrite(line.data(), row, 1, f);
        }
        fclose(f);
    }
    strcat_s(path, ".raw");
    if (fopen_s(&f, path, "wb") == 0 && f)
    {
        for (UINT y = 0; y < d.Height; y++) fwrite(static_cast<const BYTE*>(lr.pBits) + y * lr.Pitch, d.Width * 2, 1, f);
        fclose(f);
    }
    s->UnlockRect();
}

static void ConvertSurfaceDesc(const D3DSURFACE_DESC& d9, D3DSURFACE_DESC8* d8, D3DPOOL pool, DWORD usage)
{
    d8->Format = d9.Format;
    d8->Type = d9.Type;
    d8->Usage = usage;
    d8->Pool = pool;
    d8->Size = SurfaceBytes(d9.Format, d9.Width, d9.Height);
    d8->MultiSampleType = d9.MultiSampleType;
    d8->Width = d9.Width;
    d8->Height = d9.Height;
}

// ---------------------------------------------------------------- Surface8

Surface8::Surface8(Device8* dev, IDirect3DSurface9* s9, IDirect3DBaseTexture8* owner, D3DPOOL reportedPool)
    : Wrapper(dev), s9_(s9), owner_(owner), reportedPool_(reportedPool)
{
    dev->Surfaces().Add(s9, this);
}

Surface8::~Surface8()
{
    device_->Surfaces().Remove(s9_);
    s9_->Release();
}

// Takes over one reference of s9.
Surface8* Surface8::Wrap(Device8* dev, IDirect3DSurface9* s9, IDirect3DBaseTexture8* owner, D3DPOOL reportedPool)
{
    if (!s9) return nullptr;
    if (auto* existing = static_cast<Surface8*>(dev->Surfaces().Find(s9)))
    {
        existing->AddRef();
        s9->Release();
        return existing;
    }
    return new Surface8(dev, s9, owner, reportedPool);
}

HRESULT __stdcall Surface8::QueryInterface(REFIID riid, void** obj)
{
    return ReturnSelf(this, riid, obj, {&IID_IUnknown, &IID_IDirect3DSurface8});
}

HRESULT __stdcall Surface8::GetDevice(IDirect3DDevice8** device) { return ReturnDevice(device_, device); }
HRESULT __stdcall Surface8::SetPrivateData(REFGUID g, const void* d, DWORD s, DWORD f) { return s9_->SetPrivateData(g, d, s, f); }
HRESULT __stdcall Surface8::GetPrivateData(REFGUID g, void* d, DWORD* s) { return s9_->GetPrivateData(g, d, s); }
HRESULT __stdcall Surface8::FreePrivateData(REFGUID g) { return s9_->FreePrivateData(g); }

HRESULT __stdcall Surface8::GetContainer(REFIID riid, void** container)
{
    if (owner_) return owner_->QueryInterface(riid, container);
    return device_->QueryInterface(riid, container);
}

HRESULT __stdcall Surface8::GetDesc(D3DSURFACE_DESC8* desc)
{
    if (!desc) return D3DERR_INVALIDCALL;
    D3DSURFACE_DESC d9;
    HRESULT hr = s9_->GetDesc(&d9);
    if (SUCCEEDED(hr))
        ConvertSurfaceDesc(d9, desc, reportedPool_ == (D3DPOOL)-1 ? d9.Pool : reportedPool_, d9.Usage);
    return hr;
}

HRESULT __stdcall Surface8::LockRect(D3DLOCKED_RECT* lr, const RECT* rect, DWORD flags)
{
    HRESULT hr = s9_->LockRect(lr, rect, flags);
    LOG_FAIL(hr, "Surface8::LockRect");
    if (TraceBig16())
    {
        D3DSURFACE_DESC d;
        s9_->GetDesc(&d);
        static int n;
        if (d.Width >= 1024) Log("big16: lock from %p", _ReturnAddress());
        if (d.Width >= 512 && n++ < 40)
            Log("big16: Surface LockRect %p owner %p %ux%u fmt %d pool %d rect %ld,%ld-%ld,%ld flags %lx -> pitch %d", this, owner_,
                d.Width, d.Height, d.Format, d.Pool, rect ? rect->left : -1, rect ? rect->top : -1, rect ? rect->right : -1,
                rect ? rect->bottom : -1, flags, lr ? lr->Pitch : 0);
    }
    return hr;
}

HRESULT __stdcall Surface8::UnlockRect()
{
    HRESULT hr = s9_->UnlockRect();
    if (TraceBig16())
    {
        D3DSURFACE_DESC d;
        s9_->GetDesc(&d);
        static int dumps;
        if (d.Width >= 512 && (d.Format == D3DFMT_A1R5G5B5 || d.Format == D3DFMT_R5G6B5) && dumps < 4)
        {
            char name[32];
            sprintf_s(name, "big16s-%d.bmp", dumps++);
            DumpSurface16(s9_, name);
            Log("big16: dumped %s", name);
        }
    }
    if (SUCCEEDED(hr) && owner_) MarkTextureDirty(owner_);
    return hr;
}

// ---------------------------------------------------------------- Volume8

Volume8::Volume8(Device8* dev, IDirect3DVolume9* v9, IDirect3DBaseTexture8* owner, D3DPOOL reportedPool)
    : Wrapper(dev), v9_(v9), owner_(owner), reportedPool_(reportedPool)
{
    dev->Volumes().Add(v9, this);
}

Volume8::~Volume8()
{
    device_->Volumes().Remove(v9_);
    v9_->Release();
}

Volume8* Volume8::Wrap(Device8* dev, IDirect3DVolume9* v9, IDirect3DBaseTexture8* owner, D3DPOOL reportedPool)
{
    if (!v9) return nullptr;
    if (auto* existing = static_cast<Volume8*>(dev->Volumes().Find(v9)))
    {
        existing->AddRef();
        v9->Release();
        return existing;
    }
    return new Volume8(dev, v9, owner, reportedPool);
}

HRESULT __stdcall Volume8::QueryInterface(REFIID riid, void** obj)
{
    return ReturnSelf(this, riid, obj, {&IID_IUnknown, &IID_IDirect3DVolume8});
}

HRESULT __stdcall Volume8::GetDevice(IDirect3DDevice8** device) { return ReturnDevice(device_, device); }
HRESULT __stdcall Volume8::SetPrivateData(REFGUID g, const void* d, DWORD s, DWORD f) { return v9_->SetPrivateData(g, d, s, f); }
HRESULT __stdcall Volume8::GetPrivateData(REFGUID g, void* d, DWORD* s) { return v9_->GetPrivateData(g, d, s); }
HRESULT __stdcall Volume8::FreePrivateData(REFGUID g) { return v9_->FreePrivateData(g); }
HRESULT __stdcall Volume8::GetContainer(REFIID riid, void** c) { return owner_ ? owner_->QueryInterface(riid, c) : E_NOINTERFACE; }

HRESULT __stdcall Volume8::GetDesc(D3DVOLUME_DESC8* desc)
{
    if (!desc) return D3DERR_INVALIDCALL;
    D3DVOLUME_DESC d9;
    HRESULT hr = v9_->GetDesc(&d9);
    if (SUCCEEDED(hr))
    {
        desc->Format = d9.Format;
        desc->Type = d9.Type;
        desc->Usage = d9.Usage;
        desc->Pool = reportedPool_ == (D3DPOOL)-1 ? d9.Pool : reportedPool_;
        desc->Size = SurfaceBytes(d9.Format, d9.Width, d9.Height) * d9.Depth;
        desc->Width = d9.Width;
        desc->Height = d9.Height;
        desc->Depth = d9.Depth;
    }
    return hr;
}

HRESULT __stdcall Volume8::LockBox(D3DLOCKED_BOX* lb, const D3DBOX* box, DWORD flags) { return v9_->LockBox(lb, box, flags); }

HRESULT __stdcall Volume8::UnlockBox()
{
    HRESULT hr = v9_->UnlockBox();
    if (SUCCEEDED(hr) && owner_) MarkTextureDirty(owner_);
    return hr;
}

// ---------------------------------------------------------------- textures

template <class I, class T>
TextureBase<I, T>::TextureBase(Device8* dev, T* gpu, T* shadow, D3DPOOL pool, DWORD usage)
    : Wrapper<I>(dev), gpu_(gpu), shadow_(shadow), pool_(pool), usage_(usage) {}

template <class I, class T>
TextureBase<I, T>::~TextureBase()
{
    if (shadow_) shadow_->Release();
    gpu_->Release();
}

template <class I, class T>
HRESULT __stdcall TextureBase<I, T>::GetDevice(IDirect3DDevice8** device) { return ReturnDevice(this->device_, device); }

namespace
{
void MarkAllDirty(IDirect3DTexture9* t) { t->AddDirtyRect(nullptr); }
void MarkAllDirty(IDirect3DCubeTexture9* t)
{
    for (int f = 0; f < 6; f++) t->AddDirtyRect(static_cast<D3DCUBEMAP_FACES>(f), nullptr);
}
void MarkAllDirty(IDirect3DVolumeTexture9* t) { t->AddDirtyBox(nullptr); }
}  // namespace

template <class I, class T>
void TextureBase<I, T>::Flush()
{
    if (!dirty_) return;
    dirty_ = false;
    PerfCount(PerfTextureUpload);
    PerfScope timing(TimeUpload);
    // Direct3D 9 tracks dirty regions of the top level only; locks of smaller levels (mipmaps
    // the game writes itself) are not recorded. Marking everything dirty copies every level.
    MarkAllDirty(shadow_);
    HRESULT hr = this->device_->D9()->UpdateTexture(shadow_, gpu_);
    LOG_FAIL(hr, "managed texture upload");
}

template class TextureBase<IDirect3DTexture8, IDirect3DTexture9>;
template class TextureBase<IDirect3DCubeTexture8, IDirect3DCubeTexture9>;
template class TextureBase<IDirect3DVolumeTexture8, IDirect3DVolumeTexture9>;

HRESULT __stdcall Texture8::QueryInterface(REFIID riid, void** obj)
{
    return ReturnSelf(this, riid, obj, {&IID_IUnknown, &IID_IDirect3DResource8, &IID_IDirect3DBaseTexture8, &IID_IDirect3DTexture8});
}

HRESULT __stdcall Texture8::GetLevelDesc(UINT level, D3DSURFACE_DESC8* desc)
{
    if (!desc) return D3DERR_INVALIDCALL;
    D3DSURFACE_DESC d9;
    HRESULT hr = gpu_->GetLevelDesc(level, &d9);
    if (SUCCEEDED(hr)) ConvertSurfaceDesc(d9, desc, pool_, usage_);
    return hr;
}

HRESULT __stdcall Texture8::GetSurfaceLevel(UINT level, IDirect3DSurface8** surface)
{
    if (!surface) return D3DERR_INVALIDCALL;
    IDirect3DSurface9* s9 = nullptr;
    HRESULT hr = Cpu()->GetSurfaceLevel(level, &s9);
    *surface = SUCCEEDED(hr) ? Surface8::Wrap(device_, s9, Managed() ? this : nullptr, Managed() ? D3DPOOL_MANAGED : (D3DPOOL)-1) : nullptr;
    return hr;
}

HRESULT __stdcall Texture8::LockRect(UINT level, D3DLOCKED_RECT* lr, const RECT* rect, DWORD flags)
{
    HRESULT hr = Cpu()->LockRect(level, lr, rect, flags);
    LOG_FAIL(hr, "Texture8::LockRect");
    if (TraceBig16())
    {
        D3DSURFACE_DESC d;
        Cpu()->GetLevelDesc(level, &d);
        if (d.Width >= 512 && (d.Format == D3DFMT_A1R5G5B5 || d.Format == D3DFMT_R5G6B5 || d.Format == D3DFMT_X1R5G5B5))
            Log("big16: LockRect %p level %u %ux%u fmt %d pool %d rect %ld,%ld-%ld,%ld flags %lx -> pitch %d", this, level, d.Width,
                d.Height, d.Format, pool_, rect ? rect->left : -1, rect ? rect->top : -1, rect ? rect->right : -1,
                rect ? rect->bottom : -1, flags, lr ? lr->Pitch : 0);
    }
    return hr;
}

HRESULT __stdcall Texture8::UnlockRect(UINT level)
{
    HRESULT hr = Cpu()->UnlockRect(level);
    if (TraceBig16() && level == 0)
    {
        D3DSURFACE_DESC d;
        Cpu()->GetLevelDesc(0, &d);
        static int dumps;
        if (d.Width >= 512 && (d.Format == D3DFMT_A1R5G5B5 || d.Format == D3DFMT_R5G6B5) && dumps < 4)
        {
            IDirect3DSurface9* s = nullptr;
            if (SUCCEEDED(Cpu()->GetSurfaceLevel(0, &s)))
            {
                char name[32];
                sprintf_s(name, "big16-%d.bmp", dumps++);
                DumpSurface16(s, name);
                s->Release();
                Log("big16: dumped %s", name);
            }
        }
    }
    if (SUCCEEDED(hr)) MarkDirty();
    return hr;
}

HRESULT __stdcall Texture8::AddDirtyRect(const RECT* rect)
{
    HRESULT hr = Cpu()->AddDirtyRect(rect);
    MarkDirty();
    return hr;
}

HRESULT __stdcall CubeTexture8::QueryInterface(REFIID riid, void** obj)
{
    return ReturnSelf(this, riid, obj, {&IID_IUnknown, &IID_IDirect3DResource8, &IID_IDirect3DBaseTexture8, &IID_IDirect3DCubeTexture8});
}

HRESULT __stdcall CubeTexture8::GetLevelDesc(UINT level, D3DSURFACE_DESC8* desc)
{
    if (!desc) return D3DERR_INVALIDCALL;
    D3DSURFACE_DESC d9;
    HRESULT hr = gpu_->GetLevelDesc(level, &d9);
    if (SUCCEEDED(hr)) ConvertSurfaceDesc(d9, desc, pool_, usage_);
    return hr;
}

HRESULT __stdcall CubeTexture8::GetCubeMapSurface(D3DCUBEMAP_FACES face, UINT level, IDirect3DSurface8** surface)
{
    if (!surface) return D3DERR_INVALIDCALL;
    IDirect3DSurface9* s9 = nullptr;
    HRESULT hr = Cpu()->GetCubeMapSurface(face, level, &s9);
    *surface = SUCCEEDED(hr) ? Surface8::Wrap(device_, s9, Managed() ? this : nullptr, Managed() ? D3DPOOL_MANAGED : (D3DPOOL)-1) : nullptr;
    return hr;
}

HRESULT __stdcall CubeTexture8::LockRect(D3DCUBEMAP_FACES face, UINT level, D3DLOCKED_RECT* lr, const RECT* rect, DWORD flags)
{
    return Cpu()->LockRect(face, level, lr, rect, flags);
}

HRESULT __stdcall CubeTexture8::UnlockRect(D3DCUBEMAP_FACES face, UINT level)
{
    HRESULT hr = Cpu()->UnlockRect(face, level);
    if (SUCCEEDED(hr)) MarkDirty();
    return hr;
}

HRESULT __stdcall CubeTexture8::AddDirtyRect(D3DCUBEMAP_FACES face, const RECT* rect)
{
    HRESULT hr = Cpu()->AddDirtyRect(face, rect);
    MarkDirty();
    return hr;
}

HRESULT __stdcall VolumeTexture8::QueryInterface(REFIID riid, void** obj)
{
    return ReturnSelf(this, riid, obj, {&IID_IUnknown, &IID_IDirect3DResource8, &IID_IDirect3DBaseTexture8, &IID_IDirect3DVolumeTexture8});
}

HRESULT __stdcall VolumeTexture8::GetLevelDesc(UINT level, D3DVOLUME_DESC8* desc)
{
    if (!desc) return D3DERR_INVALIDCALL;
    D3DVOLUME_DESC d9;
    HRESULT hr = gpu_->GetLevelDesc(level, &d9);
    if (SUCCEEDED(hr))
    {
        desc->Format = d9.Format;
        desc->Type = d9.Type;
        desc->Usage = usage_;
        desc->Pool = pool_;
        desc->Size = SurfaceBytes(d9.Format, d9.Width, d9.Height) * d9.Depth;
        desc->Width = d9.Width;
        desc->Height = d9.Height;
        desc->Depth = d9.Depth;
    }
    return hr;
}

HRESULT __stdcall VolumeTexture8::GetVolumeLevel(UINT level, IDirect3DVolume8** volume)
{
    if (!volume) return D3DERR_INVALIDCALL;
    IDirect3DVolume9* v9 = nullptr;
    HRESULT hr = Cpu()->GetVolumeLevel(level, &v9);
    *volume = SUCCEEDED(hr) ? Volume8::Wrap(device_, v9, Managed() ? this : nullptr, Managed() ? D3DPOOL_MANAGED : (D3DPOOL)-1) : nullptr;
    return hr;
}

HRESULT __stdcall VolumeTexture8::LockBox(UINT level, D3DLOCKED_BOX* lb, const D3DBOX* box, DWORD flags)
{
    return Cpu()->LockBox(level, lb, box, flags);
}

HRESULT __stdcall VolumeTexture8::UnlockBox(UINT level)
{
    HRESULT hr = Cpu()->UnlockBox(level);
    if (SUCCEEDED(hr)) MarkDirty();
    return hr;
}

HRESULT __stdcall VolumeTexture8::AddDirtyBox(const D3DBOX* box)
{
    HRESULT hr = Cpu()->AddDirtyBox(box);
    MarkDirty();
    return hr;
}

static IDirect3DBaseTexture9* TextureOf(IDirect3DBaseTexture8* t, bool cpu)
{
    if (!t) return nullptr;
    switch (t->GetType())
    {
    case D3DRTYPE_TEXTURE: {
        auto* x = static_cast<Texture8*>(static_cast<IDirect3DTexture8*>(t));
        return cpu ? static_cast<IDirect3DBaseTexture9*>(x->Cpu()) : x->Gpu();
    }
    case D3DRTYPE_CUBETEXTURE: {
        auto* x = static_cast<CubeTexture8*>(static_cast<IDirect3DCubeTexture8*>(t));
        return cpu ? static_cast<IDirect3DBaseTexture9*>(x->Cpu()) : x->Gpu();
    }
    case D3DRTYPE_VOLUMETEXTURE: {
        auto* x = static_cast<VolumeTexture8*>(static_cast<IDirect3DVolumeTexture8*>(t));
        return cpu ? static_cast<IDirect3DBaseTexture9*>(x->Cpu()) : x->Gpu();
    }
    default:
        return nullptr;
    }
}

IDirect3DBaseTexture9* GpuTexture(IDirect3DBaseTexture8* t) { return TextureOf(t, false); }
IDirect3DBaseTexture9* CpuTexture(IDirect3DBaseTexture8* t) { return TextureOf(t, true); }

void MarkTextureDirty(IDirect3DBaseTexture8* t)
{
    switch (t->GetType())
    {
    case D3DRTYPE_TEXTURE: static_cast<Texture8*>(static_cast<IDirect3DTexture8*>(t))->MarkDirty(); break;
    case D3DRTYPE_CUBETEXTURE: static_cast<CubeTexture8*>(static_cast<IDirect3DCubeTexture8*>(t))->MarkDirty(); break;
    case D3DRTYPE_VOLUMETEXTURE: static_cast<VolumeTexture8*>(static_cast<IDirect3DVolumeTexture8*>(t))->MarkDirty(); break;
    default: break;
    }
}

void FlushTexture(IDirect3DBaseTexture8* t)
{
    switch (t->GetType())
    {
    case D3DRTYPE_TEXTURE: static_cast<Texture8*>(static_cast<IDirect3DTexture8*>(t))->Flush(); break;
    case D3DRTYPE_CUBETEXTURE: static_cast<CubeTexture8*>(static_cast<IDirect3DCubeTexture8*>(t))->Flush(); break;
    case D3DRTYPE_VOLUMETEXTURE: static_cast<VolumeTexture8*>(static_cast<IDirect3DVolumeTexture8*>(t))->Flush(); break;
    default: break;
    }
}

// ---------------------------------------------------------------- buffers

template <class I, class B, class D>
HRESULT __stdcall BufferBase<I, B, D>::GetDevice(IDirect3DDevice8** device) { return ReturnDevice(this->device_, device); }

template <class I, class B, class D>
HRESULT __stdcall BufferBase<I, B, D>::Lock(UINT offset, UINT size, BYTE** data, DWORD flags)
{
    // DISCARD and NOOVERWRITE are only valid on dynamic buffers in Direct3D 9.
    PerfCount(PerfBufferLock);
    if (!(usage_ & D3DUSAGE_DYNAMIC)) PerfCount(PerfBufferLockStatic);
    if (!(usage_ & D3DUSAGE_DYNAMIC)) flags &= ~(D3DLOCK_DISCARD | D3DLOCK_NOOVERWRITE);
    PerfScope timing(TimeLock);
    LARGE_INTEGER a, b, f;
    QueryPerformanceCounter(&a);
    HRESULT hr = b9_->Lock(offset, size, reinterpret_cast<void**>(data), flags);
    QueryPerformanceCounter(&b);
    LOG_FAIL(hr, "buffer Lock");
    QueryPerformanceFrequency(&f);
    double ms = (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart;
    static int slow;
    if (ms > 8 && slow < 30)
    {
        slow++;
        D desc = {};
        b9_->GetDesc(&desc);
        Log("buffer lock waited %.1f ms: %u bytes, usage %lx, pool %u, lock %u+%u flags %lx, from %p", ms, desc.Size, desc.Usage,
            desc.Pool, offset, size, flags, _ReturnAddress());
    }
    return hr;
}

template class BufferBase<IDirect3DVertexBuffer8, IDirect3DVertexBuffer9, D3DVERTEXBUFFER_DESC>;
template class BufferBase<IDirect3DIndexBuffer8, IDirect3DIndexBuffer9, D3DINDEXBUFFER_DESC>;

HRESULT __stdcall VertexBuffer8::QueryInterface(REFIID riid, void** obj)
{
    return ReturnSelf(this, riid, obj, {&IID_IUnknown, &IID_IDirect3DResource8, &IID_IDirect3DVertexBuffer8});
}

HRESULT __stdcall IndexBuffer8::QueryInterface(REFIID riid, void** obj)
{
    return ReturnSelf(this, riid, obj, {&IID_IUnknown, &IID_IDirect3DResource8, &IID_IDirect3DIndexBuffer8});
}

// ---------------------------------------------------------------- swap chain

HRESULT __stdcall SwapChain8::QueryInterface(REFIID riid, void** obj)
{
    return ReturnSelf(this, riid, obj, {&IID_IUnknown, &IID_IDirect3DSwapChain8});
}

ULONG __stdcall SwapChain8::Release()
{
    ULONG r = --ref_;
    if (r == 0)
    {
        sc9_->Release();
        delete this;
    }
    return r;
}

HRESULT __stdcall SwapChain8::Present(const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty)
{
    HRESULT hr = sc9_->Present(src, dst, wnd, dirty, 0);
    return hr == S_PRESENT_OCCLUDED ? D3D_OK : hr;
}

HRESULT __stdcall SwapChain8::GetBackBuffer(UINT index, D3DBACKBUFFER_TYPE type, IDirect3DSurface8** surface)
{
    if (!surface) return D3DERR_INVALIDCALL;
    IDirect3DSurface9* s9 = nullptr;
    HRESULT hr = sc9_->GetBackBuffer(index, type, &s9);
    *surface = SUCCEEDED(hr) ? Surface8::Wrap(device_, s9) : nullptr;
    return hr;
}
