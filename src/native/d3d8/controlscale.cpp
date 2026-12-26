// Menu controls at the menu's zoom.
//
// The HTML menu is laid out for 800x600 and enlarged with the browser's optical zoom
// (FrontendApplyZoom). The game's own ActiveX controls in becontrols_pc_z.dll (data grid,
// combo box, button) are windowless ATL controls: the browser gives them the zoomed rectangle,
// but they draw with fixed pixel metrics, so text and rows stayed at 800x600 size inside a
// large box.
//
// Here each of these controls keeps working in its original 800x600 coordinates:
//   IOleInPlaceObject::SetObjectRects   receives the rectangle reduced by the zoom
//   IViewObject::Draw                    draws into the zoomed rectangle through a GDI world
//                                        transform (TrueType text stays sharp)
//   IOleInPlaceObjectWindowless::OnWindowMessage   mouse positions are converted back
// The patches go into the shared interface tables of the three classes, found by creating one
// instance of each through the DLL's class factory. The movie and window-host controls are left
// alone.
#include "d3d8impl.h"
#include <ocidl.h>
#include <vector>
#include <windowsx.h>

namespace {
HMODULE g_controls;
bool g_trace;

struct Placed
{
    void* object;
    RECT device;   // rectangle in the zoomed page (device pixels)
    RECT logical;  // the same at 800x600 size
};
std::vector<Placed> g_placed;

struct Original
{
    void** table;
    void* function;
};
std::vector<Original> g_drawOriginals, g_rectsOriginals, g_messageOriginals;

void* OriginalOf(std::vector<Original>& list, void* object)
{
    void** table = *static_cast<void***>(object);
    for (auto& o : list)
        if (o.table == table) return o.function;
    return nullptr;
}

double Zoom() { return FrontendZoom() / 100.0; }

RECT Logical(const RECT& r)
{
    double z = Zoom();
    return {r.left, r.top, r.left + static_cast<LONG>((r.right - r.left) / z + 0.5), r.top + static_cast<LONG>((r.bottom - r.top) / z + 0.5)};
}

Placed* PlacedOf(void* object)
{
    for (auto& p : g_placed)
        if (p.object == object) return &p;
    return nullptr;
}

// ATL's OnDrawAdvanced turns the drawing rectangle into device units with LPtoDP before it draws
// (normalised DC). With the zoom transform on the DC that would scale the rectangle a second
// time; during a scaled draw the rectangle stays in control units.
thread_local int t_scaledDraw;
decltype(&LPtoDP) g_lpToDp;
BOOL WINAPI HookLPtoDP(HDC dc, LPPOINT points, int count)
{
    if (t_scaledDraw) return TRUE;
    return g_lpToDp(dc, points, count);
}

// Text during a scaled draw. Under the world transform GDI places each glyph at a whole control
// unit, so at 240 % every letter could be up to 2.4 pixels off ("Vancouv er"). The control's
// text calls are therefore run without the transform: coordinates are mapped to device pixels
// and the control's font is selected at the zoomed size, so GDI lays the text out at the size
// it is shown. DT_CALCRECT results and the returned height are mapped back to control units.
class DeviceText
{
public:
    explicit DeviceText(HDC dc) : dc_(dc)
    {
        if (!t_scaledDraw || GetGraphicsMode(dc) != GM_ADVANCED || !GetWorldTransform(dc, &x_)) return;
        if (x_.eM12 != 0 || x_.eM21 != 0 || x_.eM11 <= 1.01f || x_.eM22 <= 1.01f) return;
        LOGFONTA lf;
        if (!GetObjectA(GetCurrentObject(dc, OBJ_FONT), sizeof lf, &lf)) return;
        if (lf.lfHeight == 0)
        {
            TEXTMETRICA tm;
            if (!GetTextMetricsA(dc, &tm)) return;
            lf.lfHeight = -(tm.tmHeight - tm.tmInternalLeading);
        }
        lf.lfHeight = static_cast<LONG>(lf.lfHeight * x_.eM22 + (lf.lfHeight < 0 ? -0.5f : 0.5f));
        lf.lfWidth = static_cast<LONG>(lf.lfWidth * x_.eM11 + 0.5f);
        font_ = CreateFontIndirectA(&lf);
        if (!font_) return;
        oldFont_ = static_cast<HFONT>(SelectObject(dc, font_));
        ModifyWorldTransform(dc, nullptr, MWT_IDENTITY);
        active_ = true;
    }
    ~DeviceText()
    {
        if (!active_) return;
        SetWorldTransform(dc_, &x_);
        SelectObject(dc_, oldFont_);
        DeleteObject(font_);
    }
    bool Active() const { return active_; }
    int X(int x) const { return static_cast<int>(x * x_.eM11 + x_.eDx + 0.5f); }
    int Y(int y) const { return static_cast<int>(y * x_.eM22 + x_.eDy + 0.5f); }
    int BackX(int x) const { return static_cast<int>((x - x_.eDx) / x_.eM11 + 0.5f); }
    int BackY(int y) const { return static_cast<int>((y - x_.eDy) / x_.eM22 + 0.5f); }

private:
    HDC dc_;
    XFORM x_{};
    HFONT font_ = nullptr, oldFont_ = nullptr;
    bool active_ = false;
};

decltype(&DrawTextA) g_drawTextA;
decltype(&TextOutA) g_textOutA;
decltype(&TextOutW) g_textOutW;

int WINAPI HookDrawTextA(HDC dc, LPCSTR text, int count, LPRECT rect, UINT format)
{
    DeviceText device(dc);
    if (!device.Active() || !rect) return g_drawTextA(dc, text, count, rect, format);
    RECT r = {device.X(rect->left), device.Y(rect->top), device.X(rect->right), device.Y(rect->bottom)};
    int height = g_drawTextA(dc, text, count, &r, format);
    if (format & DT_CALCRECT) *rect = {device.BackX(r.left), device.BackY(r.top), device.BackX(r.right), device.BackY(r.bottom)};
    return static_cast<int>(height * 1000.0 / (device.Y(1000) - device.Y(0)) + 0.5);
}

template <typename Char, typename Fn>
BOOL DeviceTextOut(Fn original, HDC dc, int x, int y, const Char* text, int count)
{
    if (GetTextAlign(dc) & TA_UPDATECP) return original(dc, x, y, text, count);
    DeviceText device(dc);
    if (!device.Active()) return original(dc, x, y, text, count);
    return original(dc, device.X(x), device.Y(y), text, count);
}

BOOL WINAPI HookTextOutA(HDC dc, int x, int y, LPCSTR text, int count) { return DeviceTextOut(g_textOutA, dc, x, y, text, count); }
BOOL WINAPI HookTextOutW(HDC dc, int x, int y, LPCWSTR text, int count) { return DeviceTextOut(g_textOutW, dc, x, y, text, count); }

using DrawFn = HRESULT(STDMETHODCALLTYPE*)(IViewObject*, DWORD, LONG, void*, DVTARGETDEVICE*, HDC, HDC, LPCRECTL, LPCRECTL,
                                            BOOL(STDMETHODCALLTYPE*)(ULONG_PTR), ULONG_PTR);
using RectsFn = HRESULT(STDMETHODCALLTYPE*)(IOleInPlaceObject*, LPCRECT, LPCRECT);
using MessageFn = HRESULT(STDMETHODCALLTYPE*)(IOleInPlaceObjectWindowless*, UINT, WPARAM, LPARAM, LRESULT*);

HRESULT STDMETHODCALLTYPE HookDraw(IViewObject* self, DWORD aspect, LONG index, void* aspectInfo, DVTARGETDEVICE* target, HDC targetDev,
                                   HDC dc, LPCRECTL bounds, LPCRECTL wbounds, BOOL(STDMETHODCALLTYPE* cont)(ULONG_PTR), ULONG_PTR arg)
{
    auto original = reinterpret_cast<DrawFn>(OriginalOf(g_drawOriginals, self));
    if (!original) return E_UNEXPECTED;
    double z = Zoom();
    if (z == 1.0 || !bounds || !dc || GetDeviceCaps(dc, TECHNOLOGY) == DT_METAFILE)
        return original(self, aspect, index, aspectInfo, target, targetDev, dc, bounds, wbounds, cont, arg);
    RECT device = {bounds->left, bounds->top, bounds->right, bounds->bottom};
    RECT l = Logical(device);
    if (g_trace)
    {
        static int count;
        if (count++ < 400)
        {
            Log("controls: Draw %p bounds %ld,%ld-%ld,%ld", self, device.left, device.top, device.right, device.bottom);
        }
    }
    RECTL logical = {l.left, l.top, l.right, l.bottom};
    int oldMode = SetGraphicsMode(dc, GM_ADVANCED);
    XFORM saved;
    GetWorldTransform(dc, &saved);
    // device = origin + (logical - origin) * z, then the transform the DC already had
    float fz = static_cast<float>(z);
    XFORM scale = {fz, 0, 0, fz, static_cast<float>(device.left * (1 - z)), static_cast<float>(device.top * (1 - z))};
    ModifyWorldTransform(dc, &scale, MWT_LEFTMULTIPLY);
    t_scaledDraw++;
    HRESULT hr = original(self, aspect, index, aspectInfo, target, targetDev, dc, &logical, wbounds, cont, arg);
    t_scaledDraw--;
    SetWorldTransform(dc, &saved);
    if (oldMode == GM_COMPATIBLE)
    {
        ModifyWorldTransform(dc, nullptr, MWT_IDENTITY);
        SetGraphicsMode(dc, GM_COMPATIBLE);
        SetWorldTransform(dc, &saved);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE HookSetObjectRects(IOleInPlaceObject* self, LPCRECT pos, LPCRECT clip)
{
    auto original = reinterpret_cast<RectsFn>(OriginalOf(g_rectsOriginals, self));
    if (!original) return E_UNEXPECTED;
    if (!pos || Zoom() == 1.0) return original(self, pos, clip);
    Placed* p = PlacedOf(self);
    if (!p)
    {
        g_placed.push_back({self, {}, {}});
        p = &g_placed.back();
    }
    p->device = *pos;
    p->logical = Logical(*pos);
    if (g_trace)
        Log("controls: SetObjectRects %p pos %ld,%ld-%ld,%ld clip %s", self, pos->left, pos->top, pos->right, pos->bottom, clip ? "yes" : "no");
    RECT c = clip ? Logical(*clip) : p->logical;
    if (clip)
    {
        // the clip rectangle is given relative to the same page origin as the position
        double z = Zoom();
        c = {pos->left + static_cast<LONG>((clip->left - pos->left) / z), pos->top + static_cast<LONG>((clip->top - pos->top) / z),
             pos->left + static_cast<LONG>((clip->right - pos->left) / z + 0.5), pos->top + static_cast<LONG>((clip->bottom - pos->top) / z + 0.5)};
    }
    return original(self, &p->logical, &c);
}

HRESULT STDMETHODCALLTYPE HookOnWindowMessage(IOleInPlaceObjectWindowless* self, UINT msg, WPARAM wp, LPARAM lp, LRESULT* result)
{
    auto original = reinterpret_cast<MessageFn>(OriginalOf(g_messageOriginals, self));
    if (!original) return E_UNEXPECTED;
    if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST && msg != WM_MOUSEWHEEL) && Zoom() != 1.0)
    {
        if (Placed* p = PlacedOf(static_cast<IOleInPlaceObject*>(self)))
        {
            double z = Zoom();
            int x = p->device.left + static_cast<int>((GET_X_LPARAM(lp) - p->device.left) / z);
            int y = p->device.top + static_cast<int>((GET_Y_LPARAM(lp) - p->device.top) / z);
            lp = MAKELPARAM(static_cast<WORD>(x), static_cast<WORD>(y));
        }
    }
    HRESULT hr = original(self, msg, wp, lp, result);
    // A click activates the control itself (ATL InPlaceActivate), which takes its position from the
    // browser in zoomed pixels; the width of an opening combo box list comes from that position.
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDOWN || msg == WM_KEYDOWN)
    {
        if (Placed* p = PlacedOf(static_cast<IOleInPlaceObject*>(self)))
        {
            RECT device = p->device;
            HookSetObjectRects(static_cast<IOleInPlaceObject*>(self), &device, nullptr);
        }
    }
    return hr;
}

std::vector<Original> g_doVerbOriginals;
using DoVerbFn = HRESULT(STDMETHODCALLTYPE*)(IOleObject*, LONG, LPMSG, IOleClientSite*, LONG, HWND, LPCRECT);

// Activation (ATL InPlaceActivate) takes the position from the browser's GetWindowContext in
// zoomed pixels and stores it as the control's rectangle; it is put back into control units.
HRESULT STDMETHODCALLTYPE HookDoVerb(IOleObject* self, LONG verb, LPMSG msg, IOleClientSite* site, LONG index, HWND parent, LPCRECT pos)
{
    auto original = reinterpret_cast<DoVerbFn>(OriginalOf(g_doVerbOriginals, self));
    if (!original) return E_UNEXPECTED;
    HRESULT hr = original(self, verb, msg, site, index, parent, pos);
    if (g_trace)
        Log("controls: DoVerb %ld on %p pos %ld,%ld-%ld,%ld -> %08lx", verb, self, pos ? pos->left : 0, pos ? pos->top : 0,
            pos ? pos->right : 0, pos ? pos->bottom : 0, hr);
    if (pos && Zoom() != 1.0)
    {
        IOleInPlaceObject* inPlace = nullptr;
        if (SUCCEEDED(self->QueryInterface(IID_IOleInPlaceObject, reinterpret_cast<void**>(&inPlace))) && inPlace)
        {
            HookSetObjectRects(inPlace, pos, nullptr);
            inPlace->Release();
        }
    }
    return hr;
}

decltype(&FillRect) g_fillRect;
decltype(&Rectangle) g_rectangle;
int WINAPI TraceFillRect(HDC dc, const RECT* r, HBRUSH b)
{
    if (r) Log("controls: FillRect %ld,%ld-%ld,%ld", r->left, r->top, r->right, r->bottom);
    return g_fillRect(dc, r, b);
}
BOOL WINAPI TraceRectangle(HDC dc, int l, int t, int r, int b)
{
    Log("controls: Rectangle %d,%d-%d,%d", l, t, r, b);
    return g_rectangle(dc, l, t, r, b);
}

void PatchSlot(void* object, int slot, void* hook, std::vector<Original>& list)
{
    void** table = *static_cast<void***>(object);
    for (auto& o : list)
        if (o.table == table) return;  // this class is already patched
    if (table[slot] == hook) return;
    list.push_back({table, table[slot]});
    DWORD old;
    VirtualProtect(&table[slot], sizeof(void*), PAGE_READWRITE, &old);
    table[slot] = hook;
    VirtualProtect(&table[slot], sizeof(void*), old, &old);
}

bool PatchClass(const CLSID& clsid, const char* name)
{
    using GetClassObjectFn = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
    auto getClassObject = reinterpret_cast<GetClassObjectFn>(GetProcAddress(g_controls, "DllGetClassObject"));
    IClassFactory* factory = nullptr;
    if (!getClassObject || FAILED(getClassObject(clsid, IID_IClassFactory, reinterpret_cast<void**>(&factory))) || !factory)
    {
        Log("controls: no class factory for %s", name);
        return false;
    }
    IUnknown* object = nullptr;
    HRESULT hr = factory->CreateInstance(nullptr, IID_IUnknown, reinterpret_cast<void**>(&object));
    factory->Release();
    if (FAILED(hr) || !object)
    {
        Log("controls: %s not created (%08lx)", name, hr);
        return false;
    }
    IViewObject* view = nullptr;
    IOleInPlaceObjectWindowless* inPlace = nullptr;
    object->QueryInterface(IID_IViewObject, reinterpret_cast<void**>(&view));
    object->QueryInterface(IID_IOleInPlaceObjectWindowless, reinterpret_cast<void**>(&inPlace));
    bool ok = view && inPlace;
    if (ok)
    {
        PatchSlot(view, 3, reinterpret_cast<void*>(&HookDraw), g_drawOriginals);           // IViewObject::Draw
        PatchSlot(inPlace, 7, reinterpret_cast<void*>(&HookSetObjectRects), g_rectsOriginals);  // IOleInPlaceObject::SetObjectRects
        PatchSlot(inPlace, 9, reinterpret_cast<void*>(&HookOnWindowMessage), g_messageOriginals);  // ...Windowless::OnWindowMessage
        IOleObject* ole = nullptr;
        if (SUCCEEDED(object->QueryInterface(IID_IOleObject, reinterpret_cast<void**>(&ole))) && ole)
        {
            PatchSlot(ole, 11, reinterpret_cast<void*>(&HookDoVerb), g_doVerbOriginals);  // IOleObject::DoVerb
            ole->Release();
        }
    }
    Log("controls: %s %s", name, ok ? "follows the menu zoom" : "has no windowless drawing interfaces");
    if (ok && g_trace)
        Log("controls: %s Draw rva %lx, SetObjectRects rva %lx", name,
            static_cast<unsigned long>(reinterpret_cast<BYTE*>(g_drawOriginals.back().function) - reinterpret_cast<BYTE*>(g_controls)),
            static_cast<unsigned long>(reinterpret_cast<BYTE*>(g_rectsOriginals.back().function) - reinterpret_cast<BYTE*>(g_controls)));
    if (inPlace) inPlace->Release();
    if (view) view->Release();
    object->Release();
    return ok;
}
}  // namespace

// Loads the control DLL early (it is the same module COM loads later for the pages) and patches
// the drawing interfaces of its grid, combo box and button classes.
void InstallControlScaling(const char* gameDir)
{
    if (g_controls || GetEnvironmentVariableA("STEELBLADES_NO_CONTROL_SCALE", nullptr, 0)) return;
    char path[MAX_PATH];
    sprintf_s(path, "%s\\becontrols_pc_z.dll", gameDir);
    g_controls = LoadLibraryA(path);
    if (!g_controls)
    {
        Log("controls: %s not loaded (%lu)", path, GetLastError());
        return;
    }
    g_trace = GetEnvironmentVariableA("STEELBLADES_TRACE_CONTROLS", nullptr, 0) != 0;
    if (g_trace && GetEnvironmentVariableA("STEELBLADES_TRACE_CONTROL_GDI", nullptr, 0))
    {
        void* o = nullptr;
        if (PatchModuleImport(g_controls, "USER32.dll", "FillRect", reinterpret_cast<void*>(&TraceFillRect), &o)) g_fillRect = reinterpret_cast<decltype(&FillRect)>(o);
        if (PatchModuleImport(g_controls, "GDI32.dll", "Rectangle", reinterpret_cast<void*>(&TraceRectangle), &o)) g_rectangle = reinterpret_cast<decltype(&Rectangle)>(o);
    }
    void* lpToDp = nullptr;
    if (!PatchModuleImport(g_controls, "GDI32.dll", "LPtoDP", reinterpret_cast<void*>(&HookLPtoDP), &lpToDp))
    {
        Log("controls: LPtoDP import not found, controls keep their original size");
        return;
    }
    g_lpToDp = reinterpret_cast<decltype(&LPtoDP)>(lpToDp);
    if (!GetEnvironmentVariableA("STEELBLADES_NO_DEVICE_TEXT", nullptr, 0))
    {
        void* o = nullptr;
        if (PatchModuleImport(g_controls, "USER32.dll", "DrawTextA", reinterpret_cast<void*>(&HookDrawTextA), &o)) g_drawTextA = reinterpret_cast<decltype(&DrawTextA)>(o);
        if (PatchModuleImport(g_controls, "GDI32.dll", "TextOutA", reinterpret_cast<void*>(&HookTextOutA), &o)) g_textOutA = reinterpret_cast<decltype(&TextOutA)>(o);
        if (PatchModuleImport(g_controls, "GDI32.dll", "TextOutW", reinterpret_cast<void*>(&HookTextOutW), &o)) g_textOutW = reinterpret_cast<decltype(&TextOutW)>(o);
        Log("controls: text at screen resolution (DrawTextA %s, TextOutA %s, TextOutW %s)", g_drawTextA ? "ok" : "-", g_textOutA ? "ok" : "-", g_textOutW ? "ok" : "-");
    }
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    static const CLSID grid = {0x8CE6A429, 0x6651, 0x4923, {0x89, 0x1F, 0xF4, 0x07, 0x70, 0x65, 0x1E, 0x00}};
    static const CLSID button = {0x86C00171, 0x178A, 0x4F5B, {0xB8, 0x23, 0x21, 0xAD, 0xAC, 0xEA, 0x88, 0xFB}};
    static const CLSID combo = {0xA656E343, 0xCDF7, 0x4BB3, {0xBE, 0x94, 0x2F, 0xBB, 0x1D, 0x99, 0x3B, 0xD0}};
    PatchClass(grid, "BEDataGrid");
    PatchClass(button, "NhlButton");
    PatchClass(combo, "NhlComboBox");
    if (SUCCEEDED(init)) CoUninitialize();
}
