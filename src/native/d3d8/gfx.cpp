// Steel Blades d3d8.dll: picture upgrades on top of the original renderer (both profiles).
//
// steelblades.ini [display]:
//   aa=0|2|4|8       multisample anti-aliasing of the game's picture (edges of players, boards, goals)
//   af=0|2|4|8|16    anisotropic texture filtering (ice markings, crowd and boards at a flat angle)
//   sharpen=0..100   contrast-adaptive sharpening after the frame (in the spirit of AMD CAS)
//   bloom=0..100     soft glow of the brightest parts (arena lights, flashes), 0 = off
// STEELBLADES_GFX (environment, for comparisons) overrides them: "off", or e.g. "aa=4 af=16 sharpen=40".
//
// Multisampling goes onto the game's own render target and depth buffer (Device8::CreateGameTargets);
// Present resolves it into a texture and draws that into the swap chain, through the post shader when
// sharpening or bloom is on. Shaders are compiled at start with the system's d3dcompiler_47.dll.
#include "d3d8impl.h"
#include <d3dcommon.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace
{
int g_aa, g_af, g_sharpen, g_bloom;
int g_grade;  // colour style (see below)

// ---------------------------------------------------------------- settings

void ParseOverride(const char* s)
{
    if (_stricmp(s, "off") == 0 || strcmp(s, "0") == 0)
    {
        g_aa = g_af = g_sharpen = g_bloom = 0;
        return;
    }
    char buf[256];
    strncpy_s(buf, s, _TRUNCATE);
    char* ctx = nullptr;
    for (char* t = strtok_s(buf, " ,;", &ctx); t; t = strtok_s(nullptr, " ,;", &ctx))
    {
        char* eq = strchr(t, '=');
        if (!eq) continue;
        *eq = 0;
        int v = atoi(eq + 1);
        if (_stricmp(t, "aa") == 0) g_aa = v;
        else if (_stricmp(t, "af") == 0) g_af = v;
        else if (_stricmp(t, "sharpen") == 0) g_sharpen = v;
        else if (_stricmp(t, "bloom") == 0) g_bloom = v;
    }
}

// ---------------------------------------------------------------- shaders

typedef HRESULT(WINAPI* D3DCompileFn)(const void*, SIZE_T, const char*, const void*, void*, const char*, const char*, UINT, UINT,
                                      ID3DBlob**, ID3DBlob**);

// c0 = (1/w, 1/h, sharpness 0..1, bloom strength), s0 = picture, s1 = bloom
const char kFinal[] = R"(
sampler2D pic : register(s0);
sampler2D glow : register(s1);
float4 k : register(c0);
float4 main(float2 uv : TEXCOORD0) : COLOR
{
    float3 e = tex2D(pic, uv).rgb;
    float3 c = e;
#ifdef SHARPEN
    float3 b = tex2D(pic, uv + float2(0, -k.y)).rgb;
    float3 d = tex2D(pic, uv + float2(-k.x, 0)).rgb;
    float3 f = tex2D(pic, uv + float2(k.x, 0)).rgb;
    float3 h = tex2D(pic, uv + float2(0, k.y)).rgb;
    float3 mn = min(min(min(b, d), min(f, h)), e);
    float3 mx = max(max(max(b, d), max(f, h)), e);
    float3 amp = sqrt(saturate(min(mn, 1 - mx) / max(mx, 0.0001)));
    float3 w = amp * (-1.0 / lerp(8.0, 5.0, k.z));
    c = saturate(((b + d + f + h) * w + e) / (1 + 4 * w));
#endif
#ifdef BLOOM
    float3 g = tex2D(glow, uv).rgb * k.w;
    c = 1 - (1 - c) * (1 - g);  // screen blend: never clips
#endif
    return float4(c, 1);
}
)";

// c0 = (step x, step y, threshold, 0): 9-tap Gaussian along one axis (5 bilinear fetches);
// with THRESHOLD only what is brighter than c0.z passes
const char kBlur[] = R"(
sampler2D src : register(s0);
float4 k : register(c0);
float3 pick(float2 uv)
{
    float3 c = tex2D(src, uv).rgb;
#ifdef THRESHOLD
    float l = max(c.r, max(c.g, c.b));
    c *= saturate((l - k.z) / (1 - k.z)) * saturate((l - k.z) * 4);
#endif
    return c;
}
float4 main(float2 uv : TEXCOORD0) : COLOR
{
    float2 s = k.xy;
    float3 c = pick(uv) * 0.2270270;
    c += (pick(uv + s * 1.3846154) + pick(uv - s * 1.3846154)) * 0.3162162;
    c += (pick(uv + s * 3.2307692) + pick(uv - s * 3.2307692)) * 0.0702703;
    return float4(c, 1);
}
)";

// c0 = (1/w, 1/h of the source, quarter of the scale factor, 0): box filter for supersampling, four
// bilinear fetches around the target pixel (at a factor of 2 exactly its 2x2 source pixels)
const char kDown[] = R"(
sampler2D src : register(s0);
float4 k : register(c0);
float4 main(float2 uv : TEXCOORD0) : COLOR
{
    float2 o = k.xy * k.z;
    float3 c = tex2D(src, uv + float2(-o.x, -o.y)).rgb + tex2D(src, uv + float2(o.x, -o.y)).rgb +
               tex2D(src, uv + float2(-o.x, o.y)).rgb + tex2D(src, uv + float2(o.x, o.y)).rgb;
    return float4(c * 0.25, 1);
}
)";

struct Macro
{
    const char* name;
    const char* value;
};

IDirect3DPixelShader9* Compile(IDirect3DDevice9* dev, const char* src, size_t len, const Macro* macros, const char* what)
{
    static D3DCompileFn compile = nullptr;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        if (HMODULE m = LoadLibraryA("d3dcompiler_47.dll"))
            compile = reinterpret_cast<D3DCompileFn>(GetProcAddress(m, "D3DCompile"));
        if (!compile) Log("gfx: d3dcompiler_47.dll not available, no sharpening/bloom");
    }
    if (!compile) return nullptr;
    ID3DBlob *code = nullptr, *errors = nullptr;
    HRESULT hr = compile(src, len, what, macros, nullptr, "main", "ps_2_0", 1 << 15 /* OPTIMIZATION_LEVEL3 */, 0, &code, &errors);
    IDirect3DPixelShader9* ps = nullptr;
    if (SUCCEEDED(hr)) hr = dev->CreatePixelShader(static_cast<const DWORD*>(code->GetBufferPointer()), &ps);
    if (FAILED(hr))
        Log("gfx: shader %s failed %08lx %s", what, hr, errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
    if (code) code->Release();
    if (errors) errors->Release();
    return ps;
}

// ---------------------------------------------------------------- per-device resources

struct Post
{
    IDirect3DDevice9Ex* dev = nullptr;
    UINT w = 0, h = 0;
    IDirect3DTexture9* pic = nullptr;  // the resolved frame
    IDirect3DTexture9* glowA = nullptr;
    IDirect3DTexture9* glowB = nullptr;
    IDirect3DTexture9* down = nullptr;  // supersampled frame filtered to screen size
    UINT dw = 0, dh = 0;
    IDirect3DPixelShader9* downPs = nullptr;
    bool downTried = false;
    UINT gw = 0, gh = 0;
    IDirect3DPixelShader9* final = nullptr;
    IDirect3DPixelShader9* blurX = nullptr;  // with threshold
    IDirect3DPixelShader9* blurY = nullptr;
    IDirect3DStateBlock9* saved = nullptr;
    bool shadersTried = false;
    bool broken = false;  // something failed: only resolve and stretch from now on
};
Post g_post;

template <class T>
void Drop(T*& p)
{
    if (p) p->Release();
    p = nullptr;
}

void DropTargets()
{
    Drop(g_post.pic);
    Drop(g_post.glowA);
    Drop(g_post.glowB);
    Drop(g_post.down);
    g_post.w = g_post.h = 0;
    g_post.dw = g_post.dh = 0;
}

void DropAll()
{
    DropTargets();
    Drop(g_post.final);
    Drop(g_post.blurX);
    Drop(g_post.blurY);
    Drop(g_post.downPs);
    g_post.downTried = false;
    Drop(g_post.saved);
    g_post.dev = nullptr;
    g_post.shadersTried = false;
    g_post.broken = false;
}

bool WantsShader() { return g_sharpen > 0 || g_bloom > 0; }

bool Prepare(IDirect3DDevice9Ex* dev, UINT w, UINT h)
{
    if (g_post.dev != dev)
    {
        DropAll();
        g_post.dev = dev;
    }
    if (g_post.w != w || g_post.h != h)
    {
        DropTargets();
        HRESULT hr = dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &g_post.pic, nullptr);
        if (SUCCEEDED(hr) && g_bloom > 0)
        {
            g_post.gw = (std::max)(1u, w / 4);
            g_post.gh = (std::max)(1u, h / 4);
            hr = dev->CreateTexture(g_post.gw, g_post.gh, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &g_post.glowA, nullptr);
            if (SUCCEEDED(hr))
                hr = dev->CreateTexture(g_post.gw, g_post.gh, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &g_post.glowB, nullptr);
        }
        Log("gfx: post targets %ux%u (glow %ux%u) -> %08lx", w, h, g_post.gw, g_post.gh, hr);
        if (FAILED(hr))
        {
            DropTargets();
            g_post.broken = true;
            return false;
        }
        g_post.w = w;
        g_post.h = h;
    }
    if (!g_post.shadersTried && WantsShader())
    {
        g_post.shadersTried = true;
        Macro fm[3] = {};
        int n = 0;
        if (g_sharpen > 0) fm[n++] = {"SHARPEN", "1"};
        if (g_bloom > 0) fm[n++] = {"BLOOM", "1"};
        g_post.final = Compile(dev, kFinal, sizeof kFinal - 1, fm, "final");
        if (g_bloom > 0)
        {
            Macro tm[2] = {{"THRESHOLD", "1"}, {}};
            Macro none[1] = {};
            g_post.blurX = Compile(dev, kBlur, sizeof kBlur - 1, tm, "bloom-x");
            g_post.blurY = Compile(dev, kBlur, sizeof kBlur - 1, none, "bloom-y");
        }
        if (!g_post.final || (g_bloom > 0 && (!g_post.blurX || !g_post.blurY))) g_post.broken = true;
        if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &g_post.saved))) g_post.broken = true;
        Log("gfx: shaders %s", g_post.broken ? "unavailable, plain output" : "ready");
    }
    return true;
}

struct QuadVtx
{
    float x, y, z, rhw, u, v;
};

void Quad(IDirect3DDevice9Ex* dev, float l, float t, float r, float b)
{
    // -0.5: Direct3D 9 pixel centres, so texel n lands on pixel n
    QuadVtx v[4] = {{l - 0.5f, t - 0.5f, 0, 1, 0, 0},
                    {r - 0.5f, t - 0.5f, 0, 1, 1, 0},
                    {l - 0.5f, b - 0.5f, 0, 1, 0, 1},
                    {r - 0.5f, b - 0.5f, 0, 1, 1, 1}};
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(QuadVtx));
}

void SetPassState(IDirect3DDevice9Ex* dev)
{
    dev->SetVertexShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    for (DWORD s = 0; s < 2; s++)
    {
        dev->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        dev->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
    }
}

void Pass(IDirect3DDevice9Ex* dev, IDirect3DTexture9* target, IDirect3DTexture9* src, IDirect3DPixelShader9* ps, float sx, float sy,
          float threshold)
{
    IDirect3DSurface9* s = nullptr;
    if (FAILED(target->GetSurfaceLevel(0, &s))) return;
    dev->SetRenderTarget(0, s);
    D3DSURFACE_DESC d;
    s->GetDesc(&d);
    s->Release();
    D3DVIEWPORT9 vp = {0, 0, d.Width, d.Height, 0, 1};
    dev->SetViewport(&vp);
    dev->SetTexture(0, src);
    dev->SetPixelShader(ps);
    float k[4] = {sx, sy, threshold, 0};
    dev->SetPixelShaderConstantF(0, k, 1);
    Quad(dev, 0, 0, static_cast<float>(d.Width), static_cast<float>(d.Height));
}
}  // namespace

void GfxInstall(const char* ini)
{
    g_aa = GetPrivateProfileIntA("display", "aa", 0, ini);
    g_af = GetPrivateProfileIntA("display", "af", 0, ini);
    g_sharpen = GetPrivateProfileIntA("display", "sharpen", 0, ini);
    g_bloom = GetPrivateProfileIntA("display", "bloom", 0, ini);
    char env[256];
    if (GetEnvironmentVariableA("STEELBLADES_GFX", env, sizeof env)) ParseOverride(env);
    g_aa = g_aa >= 8 ? 8 : g_aa >= 4 ? 4 : g_aa >= 2 ? 2 : 0;
    g_af = g_af >= 16 ? 16 : g_af >= 8 ? 8 : g_af >= 4 ? 4 : g_af >= 2 ? 2 : 0;
    g_sharpen = (std::min)((std::max)(g_sharpen, 0), 100);
    g_bloom = (std::min)((std::max)(g_bloom, 0), 100);
    g_grade = (std::min)((std::max)(static_cast<int>(GetPrivateProfileIntA("display", "grade", 0, ini)), 0), 2);
    if (GetEnvironmentVariableA("STEELBLADES_GFX", env, sizeof env))
        if (const char* g = strstr(env, "grade=")) g_grade = (std::min)((std::max)(atoi(g + 6), 0), 2);
    Log("gfx: anti-aliasing %dx, anisotropic %dx, sharpen %d%%, bloom %d%%, colour style %d", g_aa, g_af, g_sharpen, g_bloom, g_grade);

}

D3DMULTISAMPLE_TYPE GfxMultisample(IDirect3DDevice9Ex* dev, D3DFORMAT depth, bool lockable)
{
    if (g_aa < 2 || lockable) return D3DMULTISAMPLE_NONE;
    IDirect3D9* d3d = nullptr;
    if (FAILED(dev->GetDirect3D(&d3d))) return D3DMULTISAMPLE_NONE;
    D3DDEVICE_CREATION_PARAMETERS cp = {};
    dev->GetCreationParameters(&cp);
    D3DMULTISAMPLE_TYPE ms = D3DMULTISAMPLE_NONE;
    for (int n = g_aa; n >= 2; n /= 2)
    {
        auto t = static_cast<D3DMULTISAMPLE_TYPE>(n);
        if (SUCCEEDED(d3d->CheckDeviceMultiSampleType(cp.AdapterOrdinal, cp.DeviceType, D3DFMT_X8R8G8B8, TRUE, t, nullptr)) &&
            (depth == D3DFMT_UNKNOWN || SUCCEEDED(d3d->CheckDeviceMultiSampleType(cp.AdapterOrdinal, cp.DeviceType, depth, TRUE, t, nullptr))))
        {
            ms = t;
            break;
        }
    }
    d3d->Release();
    if (ms != g_aa) Log("gfx: %dx anti-aliasing not available, using %d", g_aa, static_cast<int>(ms));
    return ms;
}

void GfxSamplerState(IDirect3DDevice9Ex* dev, DWORD stage, D3DSAMPLERSTATETYPE s, DWORD& value)
{
    if (g_af < 2) return;
    if (s == D3DSAMP_MAXANISOTROPY)
        value = g_af;
    else if (s == D3DSAMP_MINFILTER && value == D3DTEXF_LINEAR)
    {
        value = D3DTEXF_ANISOTROPIC;
        dev->SetSamplerState(stage, D3DSAMP_MAXANISOTROPY, g_af);
    }
}

// Supersampled frame: the filtered copy in screen size (nullptr: not possible, stretch instead).
static IDirect3DTexture9* DownSample(IDirect3DDevice9Ex* dev, UINT dw, UINT dh)
{
    if (!g_post.downTried)
    {
        g_post.downTried = true;
        Macro none[1] = {};
        g_post.downPs = Compile(dev, kDown, sizeof kDown - 1, none, "downsample");
    }
    if (!g_post.downPs) return nullptr;
    if (g_post.dw != dw || g_post.dh != dh)
    {
        Drop(g_post.down);
        HRESULT hr = dev->CreateTexture(dw, dh, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &g_post.down, nullptr);
        Log("gfx: supersampling %ux%u -> %ux%u -> %08lx", g_post.w, g_post.h, dw, dh, hr);
        if (FAILED(hr)) return nullptr;
        g_post.dw = dw;
        g_post.dh = dh;
    }
    float k[4] = {1.0f / g_post.w, 1.0f / g_post.h, 0.25f * g_post.w / dw, 0};
    Pass(dev, g_post.down, g_post.pic, g_post.downPs, k[0], k[1], k[2]);
    return g_post.down;
}

// Puts the game's frame (gameTarget, possibly multisampled or larger than the screen) into fit on
// bb. S_FALSE: nothing to do here, the caller stretches as before.
HRESULT GfxPresent(IDirect3DDevice9Ex* dev, IDirect3DSurface9* gameTarget, IDirect3DSurface9* bb, const RECT& fit)
{
    D3DSURFACE_DESC gd;
    gameTarget->GetDesc(&gd);
    UINT fw = static_cast<UINT>(fit.right - fit.left), fh = static_cast<UINT>(fit.bottom - fit.top);
    bool msaa = gd.MultiSampleType != D3DMULTISAMPLE_NONE;
    bool super = fw > 0 && fh > 0 && gd.Width * 4 > fw * 5;  // more than 125 %
    if (!msaa && !WantsShader() && !super) return S_FALSE;
    if (!Prepare(dev, gd.Width, gd.Height) && !msaa) return S_FALSE;

    IDirect3DSurface9* pic = nullptr;
    HRESULT hr = g_post.pic ? g_post.pic->GetSurfaceLevel(0, &pic) : E_FAIL;
    if (SUCCEEDED(hr)) hr = dev->StretchRect(gameTarget, nullptr, pic, nullptr, D3DTEXF_NONE);  // resolve
    if (FAILED(hr))
    {
        if (pic) pic->Release();
        static bool logged;
        if (!logged) Log("gfx: resolve failed %08lx", hr);
        logged = true;
        return dev->StretchRect(gameTarget, nullptr, bb, &fit, D3DTEXF_LINEAR);
    }
    if (g_post.broken || (!WantsShader() && !super))
    {
        hr = dev->StretchRect(pic, nullptr, bb, &fit, D3DTEXF_LINEAR);
        pic->Release();
        return hr;
    }

    // shader passes; the game's state comes back afterwards (render target and depth by hand)
    IDirect3DSurface9 *oldRt = nullptr, *oldDs = nullptr;
    dev->GetRenderTarget(0, &oldRt);
    dev->GetDepthStencilSurface(&oldDs);
    if (!g_post.saved && FAILED(dev->CreateStateBlock(D3DSBT_ALL, &g_post.saved)))
    {
        if (oldRt) oldRt->Release();
        if (oldDs) oldDs->Release();
        hr = dev->StretchRect(pic, nullptr, bb, &fit, D3DTEXF_LINEAR);
        pic->Release();
        return hr;
    }
    g_post.saved->Capture();
    dev->BeginScene();
    SetPassState(dev);
    dev->SetDepthStencilSurface(nullptr);
    IDirect3DTexture9* src = g_post.pic;
    UINT sw = gd.Width, sh = gd.Height;
    if (super)
        if (IDirect3DTexture9* d = DownSample(dev, fw, fh))
        {
            src = d;
            sw = fw;
            sh = fh;
        }
    if (g_bloom > 0)
    {
        IDirect3DSurface9 *a = nullptr, *from = nullptr;
        if (SUCCEEDED(g_post.glowA->GetSurfaceLevel(0, &a)) && SUCCEEDED(src->GetSurfaceLevel(0, &from)))
            dev->StretchRect(from, nullptr, a, nullptr, D3DTEXF_LINEAR);
        if (a) a->Release();
        if (from) from->Release();
        float px = 1.0f / g_post.gw, py = 1.0f / g_post.gh;
        Pass(dev, g_post.glowB, g_post.glowA, g_post.blurX, px, 0, 0.72f);
        Pass(dev, g_post.glowA, g_post.glowB, g_post.blurY, 0, py, 0);
        Pass(dev, g_post.glowB, g_post.glowA, g_post.blurY, px * 2, 0, 0);  // wider second round
        Pass(dev, g_post.glowA, g_post.glowB, g_post.blurY, 0, py * 2, 0);
    }
    if (WantsShader() && g_post.final)
    {
        dev->SetRenderTarget(0, bb);
        D3DSURFACE_DESC bd;
        bb->GetDesc(&bd);
        D3DVIEWPORT9 vp = {0, 0, bd.Width, bd.Height, 0, 1};
        dev->SetViewport(&vp);
        dev->SetTexture(0, src);
        dev->SetTexture(1, g_bloom > 0 ? g_post.glowA : nullptr);
        dev->SetPixelShader(g_post.final);
        float k[4] = {1.0f / sw, 1.0f / sh, g_sharpen / 100.0f, g_bloom / 100.0f * 0.6f};
        dev->SetPixelShaderConstantF(0, k, 1);
        Quad(dev, static_cast<float>(fit.left), static_cast<float>(fit.top), static_cast<float>(fit.right), static_cast<float>(fit.bottom));
    }
    dev->EndScene();
    if (!(WantsShader() && g_post.final))
    {
        IDirect3DSurface9* from = nullptr;
        if (SUCCEEDED(src->GetSurfaceLevel(0, &from)))
        {
            dev->StretchRect(from, nullptr, bb, &fit, D3DTEXF_LINEAR);
            from->Release();
        }
    }
    g_post.saved->Apply();
    dev->SetRenderTarget(0, oldRt);
    dev->SetDepthStencilSurface(oldDs);
    if (oldRt) oldRt->Release();
    if (oldDs) oldDs->Release();
    pic->Release();
    return D3D_OK;
}

void GfxSceneDeviceGone(IDirect3DDevice9Ex* dev);

void GfxDeviceGone(IDirect3DDevice9Ex* dev)
{
    if (g_post.dev == dev) DropAll();
    GfxSceneDeviceGone(dev);
}



// ---------------------------------------------------------------- colour style (under the HUD)
//
//   grade=0|1|2   original, TV broadcast (more contrast, cooler highlights), vivid
//
// The game draws its 3D scene and then the HUD into the same target. At the last switch from 3D to
// 2D draws of a frame the scene is copied (snapshot); at Present the pixels the 2D draws left as they
// were are scene and get the colour style, the HUD stays as drawn.
//
// Contact shadows (screen-space ambient occlusion) were tried here and dropped: the ice writes no
// depth (it is drawn over the mirrored players for the reflection), and the mirrored players do, so
// the depth buffer holds no ice to shade and false shapes under it.

namespace
{
// s0 = picture now, s1 = scene snapshot
const char kScene[] = R"(
sampler2D cur : register(s0);
sampler2D snap : register(s1);
float3 sat(float3 c, float s) { float l = dot(c, float3(0.299, 0.587, 0.114)); return lerp(l.xxx, c, s); }
float4 main(float2 uv : TEXCOORD0) : COLOR
{
    float3 o = tex2D(cur, uv).rgb;
    float3 d = abs(o - tex2D(snap, uv).rgb);
    if (max(d.r, max(d.g, d.b)) > 2.5 / 255) return float4(o, 1);  // drawn over by the HUD
#if GRADE == 1
    float l = dot(o, float3(0.299, 0.587, 0.114));
    o = lerp(o, o * o * (3 - 2 * o), 0.22);
    o += float3(-0.012, 0.0, 0.018) * smoothstep(0.55, 1.0, l);
    o = sat(o, 1.06);
#else
    o = lerp(o, o * o * (3 - 2 * o), 0.35);
    o = sat(o, 1.22);
#endif
    return float4(saturate(o), 1);
}
)";

struct Scene
{
    IDirect3DDevice9Ex* dev = nullptr;
    UINT w = 0, h = 0;
    IDirect3DTexture9* snap = nullptr;  // the scene before the HUD
    IDirect3DTexture9* cur = nullptr;   // the picture at Present
    IDirect3DPixelShader9* final = nullptr;
    IDirect3DStateBlock9* saved = nullptr;
    bool tried = false, broken = false;
    bool snapped = false;  // a snapshot this frame
    bool last3d = false;   // the last draw was a 3D one
} g_scene;

void SceneDropTargets()
{
    Drop(g_scene.snap);
    Drop(g_scene.cur);
    g_scene.w = g_scene.h = 0;
}

void SceneDropAll()
{
    SceneDropTargets();
    Drop(g_scene.final);
    Drop(g_scene.saved);
    g_scene.dev = nullptr;
    g_scene.tried = g_scene.broken = false;
}

bool ScenePrepare(IDirect3DDevice9Ex* dev, UINT w, UINT h)
{
    if (g_scene.dev != dev)
    {
        SceneDropAll();
        g_scene.dev = dev;
    }
    if (g_scene.broken) return false;
    if (!g_scene.tried)
    {
        g_scene.tried = true;
        char grade[2] = {static_cast<char>('0' + g_grade), 0};
        Macro gm[2] = {{"GRADE", grade}, {}};
        g_scene.final = Compile(dev, kScene, sizeof kScene - 1, gm, "colour style");
        if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &g_scene.saved))) g_scene.saved = nullptr;
        g_scene.broken = !g_scene.final || !g_scene.saved;
        Log("gfx: colour style %s", g_scene.broken ? "unavailable" : "ready");
        if (g_scene.broken) return false;
    }
    if (g_scene.w != w || g_scene.h != h)
    {
        SceneDropTargets();
        HRESULT hr = dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &g_scene.snap, nullptr);
        if (SUCCEEDED(hr)) hr = dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &g_scene.cur, nullptr);
        Log("gfx: scene targets %ux%u -> %08lx", w, h, hr);
        if (FAILED(hr))
        {
            SceneDropTargets();
            g_scene.broken = true;
            return false;
        }
        g_scene.w = w;
        g_scene.h = h;
    }
    return true;
}
}  // namespace

void GfxNoteDraw(IDirect3DDevice9Ex* dev, bool flat, IDirect3DSurface9* gameTarget)
{
    if (g_grade == 0 || !gameTarget || g_scene.broken) return;
    if (!flat)
    {
        g_scene.last3d = true;
        return;
    }
    if (!g_scene.last3d || !CameraInMatch()) return;
    g_scene.last3d = false;
    IDirect3DSurface9* rt = nullptr;
    dev->GetRenderTarget(0, &rt);
    if (rt) rt->Release();
    if (rt != gameTarget) return;
    D3DSURFACE_DESC d;
    gameTarget->GetDesc(&d);
    if (!ScenePrepare(dev, d.Width, d.Height)) return;
    IDirect3DSurface9* s = nullptr;
    if (SUCCEEDED(g_scene.snap->GetSurfaceLevel(0, &s)))
    {
        HRESULT hr = dev->StretchRect(gameTarget, nullptr, s, nullptr, D3DTEXF_NONE);
        g_scene.snapped = SUCCEEDED(hr);
        static bool logged;
        if (FAILED(hr) && !logged) Log("gfx: scene snapshot failed %08lx", hr);
        logged = logged || FAILED(hr);
        s->Release();
    }
}

void GfxSceneEffects(IDirect3DDevice9Ex* dev, IDirect3DSurface9* gameTarget)
{
    bool snapped = g_scene.snapped;
    g_scene.snapped = false;
    g_scene.last3d = false;
    if (!snapped || !gameTarget || g_scene.broken) return;
    D3DSURFACE_DESC d;
    gameTarget->GetDesc(&d);
    if (!ScenePrepare(dev, d.Width, d.Height)) return;
    IDirect3DSurface9 *cur = nullptr, *oldRt = nullptr, *oldDs = nullptr;
    if (FAILED(g_scene.cur->GetSurfaceLevel(0, &cur))) return;
    HRESULT hr = dev->StretchRect(gameTarget, nullptr, cur, nullptr, D3DTEXF_NONE);
    cur->Release();
    if (FAILED(hr)) return;
    dev->GetRenderTarget(0, &oldRt);
    dev->GetDepthStencilSurface(&oldDs);
    g_scene.saved->Capture();
    dev->BeginScene();
    SetPassState(dev);
    dev->SetDepthStencilSurface(nullptr);
    dev->SetRenderTarget(0, gameTarget);
    D3DVIEWPORT9 vp = {0, 0, d.Width, d.Height, 0, 1};
    dev->SetViewport(&vp);
    dev->SetTexture(0, g_scene.cur);
    dev->SetTexture(1, g_scene.snap);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    dev->SetPixelShader(g_scene.final);
    Quad(dev, 0, 0, static_cast<float>(d.Width), static_cast<float>(d.Height));
    dev->SetTexture(1, nullptr);
    dev->EndScene();
    g_scene.saved->Apply();
    dev->SetRenderTarget(0, oldRt);
    dev->SetDepthStencilSurface(oldDs);
    if (oldRt) oldRt->Release();
    if (oldDs) oldDs->Release();
    static int logged;
    if (logged++ == 0) Log("gfx: colour style applied");
}

void GfxSceneDeviceGone(IDirect3DDevice9Ex* dev)
{
    if (g_scene.dev == dev) SceneDropAll();
}
