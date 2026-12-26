// Letter spacing of the HTML menu's text at the menu zoom.
//
// The menu is zoomed with the browser's optical zoom (FrontendApplyZoom). mshtml (IE 11) draws
// text with Direct2D, but in the quirks mode the pages use it lays text out with GDI-compatible
// glyph advances of the 100 % font (hinted, whole pixels) and scales them with the zoom. Where a
// hinted small glyph is wider than its outline ("v" in Arial at 11 px), the zoomed glyph is
// followed by a visible gap: "Vancouv er", "Nashv ille".
//
// DrawGlyphRun of Direct2D's render targets is patched (the method tables are shared by all
// objects of a class and found through objects created here). For each run the advances become
// the font's design advances at the run's size, with the difference to the laid-out width shared
// out evenly between the glyphs, as letter-spacing would. The run keeps its start and its total
// width, so the page layout, clipping and hit testing stay as they were.
//
// STEELBLADES_NO_HTML_TEXT=1 switches it off; STEELBLADES_TRACE_HTML_TEXT=1 logs the first runs.
#include "d3d8impl.h"
#include <d2d1_1.h>
#include <d3d11.h>
#include <dwrite.h>
#include <vector>

namespace {
bool g_trace;
volatile LONG g_traced;

using DrawGlyphRunFn = void(STDMETHODCALLTYPE*)(ID2D1RenderTarget*, D2D1_POINT_2F, const DWRITE_GLYPH_RUN*, ID2D1Brush*, DWRITE_MEASURING_MODE);
using DrawGlyphRunDescFn = void(STDMETHODCALLTYPE*)(ID2D1DeviceContext*, D2D1_POINT_2F, const DWRITE_GLYPH_RUN*, const DWRITE_GLYPH_RUN_DESCRIPTION*,
                                                    ID2D1Brush*, DWRITE_MEASURING_MODE);
struct Patched
{
    void** table;
    void* original;
};
std::vector<Patched> g_runPatched, g_descPatched;

void* OriginalOf(const std::vector<Patched>& list, void* object)
{
    void** table = *static_cast<void***>(object);
    for (const auto& p : list)
        if (p.table == table) return p.original;
    return nullptr;
}

// Advances spread evenly from the font's own widths. Returns false to draw the run unchanged.
bool EvenAdvances(const DWRITE_GLYPH_RUN* run, std::vector<FLOAT>& out)
{
    UINT32 n = run->glyphCount;
    if (FrontendZoom() <= 100 || !run->glyphAdvances || !run->fontFace || n < 2 || n > 4096 || run->isSideways || (run->bidiLevel & 1))
        return false;
    std::vector<DWRITE_GLYPH_METRICS> metrics(n);
    if (FAILED(run->fontFace->GetDesignGlyphMetrics(run->glyphIndices, n, metrics.data(), FALSE))) return false;
    DWRITE_FONT_METRICS fm;
    run->fontFace->GetMetrics(&fm);
    if (!fm.designUnitsPerEm) return false;
    double scale = static_cast<double>(run->fontEmSize) / fm.designUnitsPerEm, natural = 0, laidOut = 0;
    for (UINT32 i = 0; i < n; i++)
    {
        natural += metrics[i].advanceWidth * scale;
        laidOut += run->glyphAdvances[i];
    }
    // Justified text and text the page squeezes or stretches keeps mshtml's positions.
    if (natural <= 0 || laidOut < natural * 0.85 || laidOut > natural * 1.25) return false;
    double extra = (laidOut - natural) / n;
    out.resize(n);
    for (UINT32 i = 0; i < n; i++) out[i] = static_cast<FLOAT>(metrics[i].advanceWidth * scale + extra);
    if (g_trace && InterlockedIncrement(&g_traced) <= 40)
    {
        char line[400];
        int k = wsprintfA(line, "html text: %u glyphs at %d/100 em, laid out %d, natural %d:", n, static_cast<int>(run->fontEmSize * 100),
                          static_cast<int>(laidOut * 100), static_cast<int>(natural * 100));
        for (UINT32 i = 0; i < n && i < 16 && k < 360; i++)
            k += wsprintfA(line + k, " %d>%d", static_cast<int>(run->glyphAdvances[i] * 100), static_cast<int>(out[i] * 100));
        Log("%s", line);
    }
    return true;
}

void STDMETHODCALLTYPE HookDrawGlyphRun(ID2D1RenderTarget* self, D2D1_POINT_2F origin, const DWRITE_GLYPH_RUN* run, ID2D1Brush* brush,
                                        DWRITE_MEASURING_MODE mode)
{
    auto original = reinterpret_cast<DrawGlyphRunFn>(OriginalOf(g_runPatched, self));
    std::vector<FLOAT> advances;
    if (run && EvenAdvances(run, advances))
    {
        DWRITE_GLYPH_RUN copy = *run;
        copy.glyphAdvances = advances.data();
        return original(self, origin, &copy, brush, mode);
    }
    original(self, origin, run, brush, mode);
}

void STDMETHODCALLTYPE HookDrawGlyphRunDesc(ID2D1DeviceContext* self, D2D1_POINT_2F origin, const DWRITE_GLYPH_RUN* run,
                                            const DWRITE_GLYPH_RUN_DESCRIPTION* desc, ID2D1Brush* brush, DWRITE_MEASURING_MODE mode)
{
    auto original = reinterpret_cast<DrawGlyphRunDescFn>(OriginalOf(g_descPatched, self));
    std::vector<FLOAT> advances;
    if (run && EvenAdvances(run, advances))
    {
        DWRITE_GLYPH_RUN copy = *run;
        copy.glyphAdvances = advances.data();
        return original(self, origin, &copy, desc, brush, mode);
    }
    original(self, origin, run, desc, brush, mode);
}

void PatchSlot(void* object, int slot, void* hook, std::vector<Patched>& list, const char* what)
{
    void** table = *static_cast<void***>(object);
    for (const auto& p : list)
        if (p.table == table) return;
    DWORD old;
    if (!VirtualProtect(&table[slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return;
    list.push_back({table, table[slot]});
    table[slot] = hook;
    VirtualProtect(&table[slot], sizeof(void*), old, &old);
    Log("html text: %s patched (table %p)", what, table);
}

constexpr int kRenderTargetDrawGlyphRun = 29;   // ID2D1RenderTarget::DrawGlyphRun
constexpr int kDeviceContextDrawGlyphRun = 82;  // ID2D1DeviceContext::DrawGlyphRun with description
}  // namespace

// Called once mshtml.dll is loaded (when the first menu view is zoomed).
void InstallHtmlTextSpacing()
{
    static bool done;
    if (done || !GetModuleHandleA("mshtml.dll")) return;
    done = true;
    if (GetEnvironmentVariableA("STEELBLADES_NO_HTML_TEXT", nullptr, 0)) return;
    g_trace = GetEnvironmentVariableA("STEELBLADES_TRACE_HTML_TEXT", nullptr, 0) != 0;

    ID2D1Factory1* factory = nullptr;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory1), nullptr, reinterpret_cast<void**>(&factory))))
    {
        Log("html text: no Direct2D factory");
        return;
    }
    // Device contexts, on a hardware and on a WARP device (mshtml uses one of them).
    for (D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
    {
        ID3D11Device* d3d = nullptr;
        if (FAILED(D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d3d, nullptr, nullptr)))
            continue;
        IDXGIDevice* dxgi = nullptr;
        ID2D1Device* device = nullptr;
        ID2D1DeviceContext* dc = nullptr;
        if (SUCCEEDED(d3d->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi))) &&
            SUCCEEDED(factory->CreateDevice(dxgi, &device)) &&
            SUCCEEDED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc)))
        {
            PatchSlot(dc, kRenderTargetDrawGlyphRun, reinterpret_cast<void*>(&HookDrawGlyphRun), g_runPatched, "device context DrawGlyphRun");
            PatchSlot(dc, kDeviceContextDrawGlyphRun, reinterpret_cast<void*>(&HookDrawGlyphRunDesc), g_descPatched, "device context DrawGlyphRun (description)");
        }
        if (dc) dc->Release();
        if (device) device->Release();
        if (dxgi) dxgi->Release();
        d3d->Release();
    }
    // GDI-compatible render target, in case mshtml draws into a DC.
    ID2D1DCRenderTarget* dcTarget = nullptr;
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                                       D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (SUCCEEDED(factory->CreateDCRenderTarget(&props, &dcTarget)))
    {
        PatchSlot(dcTarget, kRenderTargetDrawGlyphRun, reinterpret_cast<void*>(&HookDrawGlyphRun), g_runPatched, "DC render target DrawGlyphRun");
        dcTarget->Release();
    }
    factory->Release();
}
