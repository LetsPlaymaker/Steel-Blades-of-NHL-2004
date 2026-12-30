// Steel Blades d3d8.dll: the loading screen before a match (both games, Classic and Steel Blades).
//
// The screen shows a photo of the game setup page with team cards, key players and a legend, and
// in the middle the loading bar of CLoadBarCircle (fe/loadbar, 0x6C3020). Two changes:
//
//  - The bar is too long: it starts on the arena picture's black stripe (by design) but reaches
//    down into the legend ("Speedster"). Its matrix is built by 0x6C2980 (scale and position in
//    640x480 units times the screen size); both calls of it (0x6C30D2 init, 0x6C2BB8) go through
//    LoadBarMatrix, which shrinks the bar about its top edge so it ends above the legend.
//
//  - Today's PCs load in about 3 s; the screen was gone before it could be read. The loading
//    waits (0x558004 and 0x55DA20: servicing 0x654FB0 and sleeping 0x655760(10) until loaded)
//    end with 0x558091 call 0x6C3310 / 0x55DA41 call 0x6C3520, which stop the bar. Hold sits in
//    those calls: it keeps the screen up (the same service calls, so the bar keeps turning) until a
//    button is pressed and released: left mouse button, Enter, Space, pad A or Start. Meanwhile
//    "Click to continue" pulses in the bottom corners of the legend box (LoadScreenOverlay).
//
// Tests: with STEELBLADES_TEST set (tours) the screen continues by itself after 1.5 s;
// STEELBLADES_LOADWAIT=<ms> sets that time, 0 waits for a real (test pad) press.
#define NOMINMAX
#include "d3d8impl.h"
#include <xinput.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
bool g_on;
volatile bool g_holding;
DWORD g_holdStart;
DWORD g_autoMs;  // 0: wait for a press

// --- loading bar size -------------------------------------------------------------------------

// The bar spans 168..398 of 480 (measured), its matrix places it at y 227: the top is 59 units
// above the position, the bottom 171 below. Shrunk to 82 % about the top it ends at 357, above the
// legend box (373).
constexpr float kBarScale = 0.82f;
constexpr float kBarTopAbove = 59.0f / 227.0f;  // of the position's y

void __cdecl LoadBarShrink(BYTE* bar)
{
    if (!g_on || !bar) return;
    float* m = reinterpret_cast<float*>(bar + 0x1C);
    float top = m[13] * (1.0f - kBarTopAbove);
    for (int r = 0; r < 3; r++)
    {
        m[r * 4 + 0] *= kBarScale;
        m[r * 4 + 1] *= kBarScale;
    }
    m[13] = top + (m[13] - top) * kBarScale;
    static bool logged;
    if (!logged)
    {
        logged = true;
        Log("loading: bar shrunk to %.0f %% (scale %.2f %.2f, at %.0f %.0f)", kBarScale * 100, m[0], m[5], m[12], m[13]);
    }
}

__declspec(naked) void LoadBarMatrix()
{
    __asm {
        push ecx
        mov eax, 0x6C2980
        call eax
        call LoadBarShrink  // the bar object is still on the stack
        pop ecx
        ret
    }
}

// Redirects an existing `call rel32` at `site` (checked to target `expected`) to `target`.
bool RedirectCall(DWORD site, DWORD expected, void* target, const char* name)
{
    auto* code = reinterpret_cast<BYTE*>(static_cast<UINT_PTR>(site));
    if (code[0] != 0xE8 || site + 5 + *reinterpret_cast<INT32*>(code + 1) != expected)
    {
        Log("patch %s: unexpected code at %08lx, not applied", name, site);
        return false;
    }
    DWORD old;
    VirtualProtect(code, 5, PAGE_EXECUTE_READWRITE, &old);
    *reinterpret_cast<INT32*>(code + 1) = static_cast<INT32>(reinterpret_cast<BYTE*>(target) - (code + 5));
    VirtualProtect(code, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), code, 5);
    return true;
}

// --- waiting for a button ---------------------------------------------------------------------

bool AnyContinueInput()
{
    WORD pad = PadButtonsAny() & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START);
    if (pad) return true;
    if (!GameWindowInFront()) return false;
    return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RETURN) | GetAsyncKeyState(VK_SPACE)) & 0x8000) != 0;
}

void Hold()
{
    using ServiceFn = void(__cdecl*)(int);
    auto service = reinterpret_cast<ServiceFn>(0x654FB0);
    auto pause = reinterpret_cast<ServiceFn>(0x655760);
    if (!g_on || !*reinterpret_cast<void**>(0x7E2B78)) return;
    Log("loading: done, waiting for a button%s", g_autoMs ? " (test: continues by itself)" : "");
    g_holdStart = GetTickCount();
    g_holding = true;
    bool released = false;  // a button still held from the menu does not count
    bool pressed = false;
    for (;;)
    {
        service(0);
        pause(10);
        MSG msg;
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        bool down = AnyContinueInput();
        if (!down) released = true;
        if (released && down) pressed = true;
        if (pressed && !down) break;  // continue on release: the press does not reach the match
        if (g_autoMs && GetTickCount() - g_holdStart > g_autoMs) break;
    }
    g_holding = false;
    Log("loading: continue after %.1f s", (GetTickCount() - g_holdStart) / 1000.0);
}

// The two ends of a loading wait: 0x558091 call 0x6C3310 (stop the bar) and 0x55DA41 call
// 0x6C3520 (stop and delete it).
void __cdecl HoldThenStop()
{
    Hold();
    reinterpret_cast<void(__cdecl*)()>(0x6C3310)();
}

void __cdecl HoldThenDelete()
{
    Hold();
    reinterpret_cast<void(__cdecl*)()>(0x6C3520)();
}

// --- "Click to continue" --------------------------------------------------------------------

IDirect3DDevice9Ex* g_texDev;
IDirect3DTexture9* g_text;  // the words, alpha = coverage
IDirect3DTexture9* g_glow;  // a soft halo around them
int g_texW, g_texH, g_texFor;  // texture size, made for this screen height

void ReleaseTextures()
{
    if (g_text) g_text->Release();
    if (g_glow) g_glow->Release();
    g_text = g_glow = nullptr;
    g_texDev = nullptr;
    g_texFor = 0;
}

IDirect3DTexture9* MakeTexture(IDirect3DDevice9Ex* dev, const std::vector<BYTE>& alpha, int w, int h)
{
    IDirect3DTexture9* t = nullptr;
    if (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t, nullptr))) return nullptr;
    D3DLOCKED_RECT r;
    if (FAILED(t->LockRect(0, &r, nullptr, D3DLOCK_DISCARD)))
    {
        t->Release();
        return nullptr;
    }
    for (int y = 0; y < h; y++)
    {
        auto* row = reinterpret_cast<DWORD*>(static_cast<BYTE*>(r.pBits) + y * r.Pitch);
        for (int x = 0; x < w; x++) row[x] = (static_cast<DWORD>(alpha[y * w + x]) << 24) | 0xFFFFFF;
    }
    t->UnlockRect(0);
    return t;
}

// Renders the words with GDI (bold, like the screen's own captions) and blurs a copy for the glow.
bool MakeTextures(IDirect3DDevice9Ex* dev, int screenHeight)
{
    ReleaseTextures();
    int px = std::max(14, static_cast<int>(screenHeight * 0.026f + 0.5f));
    int pad = px / 2;
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT font = CreateFontA(-px, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, ANSI_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, "Arial");
    HGDIOBJ oldFont = SelectObject(dc, font);
    const char* text = "Click to continue";
    SIZE size;
    GetTextExtentPoint32A(dc, text, static_cast<int>(strlen(text)), &size);
    int w = size.cx + 2 * pad, h = size.cy + 2 * pad;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bmp)
    {
        HGDIOBJ oldBmp = SelectObject(dc, bmp);
        memset(bits, 0, static_cast<size_t>(w) * h * 4);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        TextOutA(dc, pad, pad, text, static_cast<int>(strlen(text)));
        GdiFlush();
        std::vector<BYTE> a(static_cast<size_t>(w) * h);
        const auto* p = static_cast<const DWORD*>(bits);
        for (int i = 0; i < w * h; i++) a[i] = static_cast<BYTE>((p[i] >> 8) & 0xFF);  // green channel
        // glow: two box blurs (about a Gaussian), radius a fifth of the letter height
        std::vector<BYTE> g = a, tmp(a.size());
        int rad = std::max(2, px / 5);
        for (int pass = 0; pass < 2; pass++)
        {
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    int sum = 0, cnt = 0;
                    for (int k = -rad; k <= rad; k++)
                        if (x + k >= 0 && x + k < w) sum += g[y * w + x + k], cnt++;
                    tmp[y * w + x] = static_cast<BYTE>(sum / cnt);
                }
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    int sum = 0, cnt = 0;
                    for (int k = -rad; k <= rad; k++)
                        if (y + k >= 0 && y + k < h) sum += tmp[(y + k) * w + x], cnt++;
                    g[y * w + x] = static_cast<BYTE>(std::min(255, sum * 2 / cnt));
                }
        }
        g_text = MakeTexture(dev, a, w, h);
        g_glow = MakeTexture(dev, g, w, h);
        ok = g_text && g_glow;
        SelectObject(dc, oldBmp);
        DeleteObject(bmp);
    }
    SelectObject(dc, oldFont);
    DeleteObject(font);
    DeleteDC(dc);
    if (!ok)
    {
        ReleaseTextures();
        return false;
    }
    g_texDev = dev;
    g_texW = w;
    g_texH = h;
    g_texFor = screenHeight;
    return true;
}

void Quad(OverlayTexVtx* v, int& n, float x0, float y0, float x1, float y1, D3DCOLOR c)
{
    // pixel centres: -0.5 so the texels land on pixels
    x0 -= 0.5f, y0 -= 0.5f, x1 -= 0.5f, y1 -= 0.5f;
    const OverlayTexVtx a = {x0, y0, 0, 1, c, 0, 0}, b = {x1, y0, 0, 1, c, 1, 0}, d = {x0, y1, 0, 1, c, 0, 1}, e = {x1, y1, 0, 1, c, 1, 1};
    v[n++] = a, v[n++] = b, v[n++] = d;
    v[n++] = b, v[n++] = e, v[n++] = d;
}
}  // namespace

void LoadScreenInstall(bool steelBlades)
{
    g_on = steelBlades;
    if (!g_on) return;
    char value[16];
    if (GetEnvironmentVariableA("STEELBLADES_LOADWAIT", value, sizeof value))
        g_autoMs = strtoul(value, nullptr, 10);
    else if (GetEnvironmentVariableA("STEELBLADES_TEST", value, sizeof value))
        g_autoMs = 1500;
    bool bar = RedirectCall(0x6C30D2, 0x6C2980, reinterpret_cast<void*>(&LoadBarMatrix), "loading bar size") &&
               RedirectCall(0x6C2BB8, 0x6C2980, reinterpret_cast<void*>(&LoadBarMatrix), "loading bar size");
    bool hold = RedirectCall(0x558091, 0x6C3310, reinterpret_cast<void*>(&HoldThenStop), "loading screen waits for a button") &&
                RedirectCall(0x55DA41, 0x6C3520, reinterpret_cast<void*>(&HoldThenDelete), "loading screen waits for a button");
    Log("patch loading screen: bar size %s, wait for a button %s", bar ? "applied" : "NOT applied", hold ? "applied" : "NOT applied");
}

void LoadScreenDeviceGone(IDirect3DDevice9Ex* dev)
{
    if (g_texDev == dev) ReleaseTextures();
}

void LoadScreenOverlay(IDirect3DDevice9Ex* dev)
{
    if (!g_holding)
    {
        if (g_texDev) ReleaseTextures();  // the textures hold the device: not past the screen
        return;
    }
    IDirect3DSurface9* rt = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt) return;
    D3DSURFACE_DESC d;
    rt->GetDesc(&d);
    rt->Release();
    if (g_texDev != dev || g_texFor != static_cast<int>(d.Height))
        if (!MakeTextures(dev, d.Height)) return;

    // The photo fills the picture (4:3 with borders when widescreen is off).
    float H = static_cast<float>(d.Height);
    float W = std::min(static_cast<float>(d.Width), H * static_cast<float>(DisplayAspect()));
    float X = (d.Width - W) * 0.5f;
    // legend box: x 2.8 %..96.7 % of the picture, last row of the legend at 94.2 % of the height
    float cy = H * 0.942f;
    float left = X + W * 0.028f + W * 0.012f, right = X + W * 0.967f - W * 0.012f;
    float y0 = std::floor(cy - g_texH * 0.5f), y1 = y0 + g_texH;
    float lx0 = std::floor(left - g_texH * 0.25f), rx1 = std::floor(right + g_texH * 0.25f);

    // a gentle glow: 1.8 s per breath
    float t = static_cast<float>((GetTickCount() - g_holdStart) % 1800) / 1800.0f;
    float s = 0.5f - 0.5f * cosf(t * 6.2831853f);
    auto argb = [](float a, int r, int g, int b) { return D3DCOLOR_ARGB(static_cast<int>(a * 255.0f + 0.5f), r, g, b); };
    D3DCOLOR glow = argb(0.10f + 0.55f * s, 255, 214, 40);
    D3DCOLOR shadow = argb(0.55f, 0, 0, 0);
    D3DCOLOR text = argb(0.80f + 0.20f * s, 255, 236, 70);

    OverlayTexVtx v[12];
    int n = 0;
    Quad(v, n, lx0, y0, lx0 + g_texW, y1, glow);
    Quad(v, n, rx1 - g_texW, y0, rx1, y1, glow);
    OverlayTexturedTriangles(dev, v, n, g_glow);
    float o = std::max(1.0f, H / 720.0f);
    n = 0;
    Quad(v, n, lx0 + o, y0 + o, lx0 + g_texW + o, y1 + o, shadow);
    Quad(v, n, rx1 - g_texW + o, y0 + o, rx1 + o, y1 + o, shadow);
    OverlayTexturedTriangles(dev, v, n, g_text);
    n = 0;
    Quad(v, n, lx0, y0, lx0 + g_texW, y1, text);
    Quad(v, n, rx1 - g_texW, y0, rx1, y1, text);
    OverlayTexturedTriangles(dev, v, n, g_text);
}
