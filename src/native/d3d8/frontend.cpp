// Steel Blades d3d8.dll: access to the game's HTML front end (the menu).
//
// The menu is an Internet Explorer view inside the game window. Everything that touches it runs
// on the game's UI thread: a helper thread finds the window, subclasses it, and posts private
// messages that the subclass procedure handles there (no cross-thread COM calls).
//
// Diagnostics (environment):
//   STEELBLADES_CAPTURE_FRONTEND=<seconds>  save the rendered menu every <seconds> to
//                                           steelblades-frontend.bmp next to the DLL
#include "d3d8impl.h"
#include <dispex.h>
#include <mshtml.h>
#include <oleacc.h>
#include <string>
#include <vector>
#include <exdisp.h>
#include <servprov.h>
#include <shlguid.h>

namespace
{
constexpr UINT WM_SB_CAPTURE = WM_APP + 0x5B1;

HWND g_gameWindow;
WNDPROC g_originalProc;
UINT g_htmlGetObject;
char g_capturePath[MAX_PATH];

struct FindData
{
    DWORD pid;
    HWND found;
};

BOOL CALLBACK FindIeServer(HWND child, LPARAM lp)
{
    char cls[64];
    if (IsWindowVisible(child) && GetClassNameA(child, cls, sizeof cls) && strcmp(cls, "Internet Explorer_Server") == 0)
    {
        reinterpret_cast<FindData*>(lp)->found = child;
        return FALSE;
    }
    return TRUE;
}

HWND VisibleIeServer(HWND top)
{
    FindData fd{GetCurrentProcessId(), nullptr};
    EnumChildWindows(top, FindIeServer, reinterpret_cast<LPARAM>(&fd));
    return fd.found;
}

IHTMLDocument2* DocumentOf(HWND ieServer)
{
    using ObjectFromLresultFn = HRESULT(WINAPI*)(LRESULT, REFIID, WPARAM, void**);
    static auto objectFromLresult = reinterpret_cast<ObjectFromLresultFn>(
        GetProcAddress(LoadLibraryA("oleacc.dll"), "ObjectFromLresult"));
    if (!objectFromLresult) return nullptr;
    DWORD_PTR result = 0;
    if (!SendMessageTimeoutA(ieServer, g_htmlGetObject, 0, 0, SMTO_ABORTIFHUNG, 2000, &result) || !result) return nullptr;
    IHTMLDocument2* doc = nullptr;
    if (FAILED(objectFromLresult(static_cast<LRESULT>(result), IID_IHTMLDocument2, 0, reinterpret_cast<void**>(&doc)))) return nullptr;
    return doc;
}

bool SaveBmp(const char* path, int w, int h, const void* pixels)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") != 0 || !f) return false;
    DWORD size = static_cast<DWORD>(w) * h * 4;
    BITMAPFILEHEADER fh = {0x4D42, 54 + size, 0, 0, 54};
    BITMAPINFOHEADER ih = {sizeof ih, w, -h, 1, 32, BI_RGB, size, 2835, 2835, 0, 0};
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&ih, sizeof ih, 1, f);
    fwrite(pixels, size, 1, f);
    fclose(f);
    return true;
}

void CaptureFrontend(const char* path)
{
    HWND ie = VisibleIeServer(g_gameWindow);
    if (!ie)
    {
        Log("frontend: no visible HTML view");
        return;
    }
    IHTMLDocument2* doc = DocumentOf(ie);
    if (!doc)
    {
        Log("frontend: document not available");
        return;
    }
    BSTR url = nullptr, state = nullptr;
    doc->get_URL(&url);
    doc->get_readyState(&state);
    RECT rc;
    GetClientRect(ie, &rc);
    Log("frontend: %ls [%ls] view %ldx%ld", url ? url : L"?", state ? state : L"?", rc.right, rc.bottom);
    SysFreeString(url);
    SysFreeString(state);

    {
        IOleWindow* dw = nullptr;
        HWND docWnd = nullptr;
        HRESULT hrDw = doc->QueryInterface(IID_IOleWindow, reinterpret_cast<void**>(&dw));
        HRESULT hrGw = dw ? dw->GetWindow(&docWnd) : E_POINTER;
        IOleInPlaceActiveObject* active = nullptr;
        HRESULT hrAct = doc->QueryInterface(IID_IOleInPlaceActiveObject, reinterpret_cast<void**>(&active));
        Log("frontend: document IOleWindow %08lx GetWindow %08lx hwnd %p (IE server %p), active object %08lx, foreground %p",
            hrDw, hrGw, docWnd, ie, hrAct, GetForegroundWindow());
        if (active) active->Release();
        if (dw) dw->Release();
    }
    // Activation state of embedded controls (the movie control needs its own window).
    IHTMLElementCollection* all = nullptr;
    if (SUCCEEDED(doc->get_all(&all)) && all)
    {
        VARIANT name, index;
        name.vt = VT_BSTR;
        name.bstrVal = SysAllocString(L"NHLMovie");
        index.vt = VT_I4;
        index.lVal = 0;
        IDispatch* item = nullptr;
        if (SUCCEEDED(all->item(name, index, &item)) && item)
        {
            IHTMLObjectElement* obj = nullptr;
            if (SUCCEEDED(item->QueryInterface(IID_IHTMLObjectElement, reinterpret_cast<void**>(&obj))))
            {
                IDispatch* control = nullptr;
                obj->get_object(&control);
                HWND controlWnd = nullptr;
                IOleInPlaceObject* ipo = nullptr;
                HRESULT hrIpo = control ? control->QueryInterface(IID_IOleInPlaceObject, reinterpret_cast<void**>(&ipo)) : E_POINTER;
                HRESULT hrWnd = ipo ? ipo->GetWindow(&controlWnd) : E_POINTER;
                IUnknown* wl = nullptr;
                HRESULT hrWl = control ? control->QueryInterface(IID_IOleInPlaceObjectWindowless, reinterpret_cast<void**>(&wl)) : E_POINTER;
                Log("frontend: NHLMovie control %p, IOleInPlaceObject %08lx, GetWindow %08lx hwnd %p, windowless iface %08lx",
                    control, hrIpo, hrWnd, controlWnd, hrWl);
                IHTMLElement* el = nullptr;
                if (SUCCEEDED(item->QueryInterface(IID_IHTMLElement, reinterpret_cast<void**>(&el))))
                {
                    long x = 0, y = 0, w = 0, h = 0;
                    el->get_offsetLeft(&x);
                    el->get_offsetTop(&y);
                    el->get_offsetWidth(&w);
                    el->get_offsetHeight(&h);
                    Log("frontend: NHLMovie element at %ld,%ld size %ldx%ld", x, y, w, h);
                    el->Release();
                }
                IOleObject* oo = nullptr;
                if (control && SUCCEEDED(control->QueryInterface(IID_IOleObject, reinterpret_cast<void**>(&oo))))
                {
                    IOleClientSite* site = nullptr;
                    oo->GetClientSite(&site);
                    DWORD misc = 0;
                    oo->GetMiscStatus(DVASPECT_CONTENT, &misc);
                    Log("frontend: NHLMovie client site %p, misc status %08lx", site, misc);
                    if (site) site->Release();
                    oo->Release();
                }
                if (wl) wl->Release();
                if (ipo) ipo->Release();
                if (control) control->Release();
                obj->Release();
            }
            item->Release();
        }
        VariantClear(&name);
        all->Release();
    }

    IViewObject* view = nullptr;
    if (SUCCEEDED(doc->QueryInterface(IID_IViewObject, reinterpret_cast<void**>(&view))) && rc.right > 0 && rc.bottom > 0)
    {
        HDC screen = GetDC(nullptr);
        HDC mem = CreateCompatibleDC(screen);
        BITMAPINFO bi = {};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), rc.right, -rc.bottom, 1, 32, BI_RGB};
        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(mem, dib);
        RECTL bounds = {0, 0, rc.right, rc.bottom};
        HRESULT hr = view->Draw(DVASPECT_CONTENT, -1, nullptr, nullptr, nullptr, mem, &bounds, nullptr, nullptr, 0);
        if (FAILED(hr))
        {
            // Fallback: let the page body render itself.
            IHTMLElement* body = nullptr;
            IHTMLElementRender* render = nullptr;
            if (SUCCEEDED(doc->get_body(&body)) && body &&
                SUCCEEDED(body->QueryInterface(IID_IHTMLElementRender, reinterpret_cast<void**>(&render))))
            {
                hr = render->DrawToDC(mem);
                Log("frontend: DrawToDC -> %08lx", hr);
                render->Release();
            }
            if (body) body->Release();
            if (FAILED(hr))
            {
                BOOL ok = PrintWindow(ie, mem, 0);
                Log("frontend: PrintWindow -> %d", ok);
                hr = ok ? S_OK : E_FAIL;
            }
        }
        GdiFlush();
        if (SUCCEEDED(hr)) SaveBmp(path, rc.right, rc.bottom, bits);
        Log("frontend: capture -> %08lx", hr);
        if (GetEnvironmentVariableA("STEELBLADES_TRACE_HTML_TEXT", nullptr, 0))
            Log("frontend: modules d2d1 %p dwrite %p d3d10_1 %p d3d11 %p dxgi %p msls31 %p", GetModuleHandleA("d2d1.dll"), GetModuleHandleA("dwrite.dll"),
                GetModuleHandleA("d3d10_1.dll"), GetModuleHandleA("d3d11.dll"), GetModuleHandleA("dxgi.dll"), GetModuleHandleA("msls31.dll"));
        SelectObject(mem, old);
        DeleteObject(dib);
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        view->Release();
    }
    doc->Release();
}

BOOL CALLBACK CollectIeServers(HWND child, LPARAM lp)
{
    char cls[64];
    if (GetClassNameA(child, cls, sizeof cls) && strcmp(cls, "Internet Explorer_Server") == 0)
        reinterpret_cast<std::vector<HWND>*>(lp)->push_back(child);
    return TRUE;
}

struct ZoomState
{
    HWND view;
    IWebBrowser2* browser;
    std::wstring url;
    int percent;
};
std::vector<ZoomState> g_zoomed;
}  // namespace

void FrontendSetWindow(HWND game)
{
    g_gameWindow = game;
}

void FrontendCapture()
{
    if (g_gameWindow && g_capturePath[0]) CaptureFrontend(g_capturePath);
}

namespace {
bool RunScript(IHTMLDocument2* doc, const wchar_t* script)
{
    IHTMLWindow2* win = nullptr;
    if (FAILED(doc->get_parentWindow(&win)) || !win) return false;
    BSTR code = SysAllocString(script);
    BSTR lang = SysAllocString(L"JScript");
    VARIANT result;
    VariantInit(&result);
    HRESULT hr = win->execScript(code, lang, &result);
    VariantClear(&result);
    SysFreeString(code);
    SysFreeString(lang);
    win->Release();
    return SUCCEEDED(hr);
}

// The page reports images that did not load (in the menu frame and its sub-frames) through the
// title of the top document, where the test reads it back.
const wchar_t kBrokenImageCheck[] =
    L"(function(){var r=[];function chk(d){try{for(var i=0;i<d.images.length;i++){var m=d.images[i];"
    L"if(m.src&&(!m.complete||m.fileSize<0||m.fileSize=='-1'))r.push(m.src.replace(/^.*\\/fe\\//i,'fe/'));}"
    L"for(var f=0;f<d.frames.length;f++)chk(d.frames[f].document);}catch(e){}}chk(document);"
    L"var g=System.GUI,c=g.currentScreenObj;"
    L"document.title='SB:'+r.length+':'+r.join(' ')+' [nav '+g.isNavigatingProp+' timer '+__navigatecapturetimer__+"
    L"' screen '+(c?c.getScreenSrc():'-')+' frame '+document.frames['Editorial_Frame'].document.readyState+']';})();";

std::wstring TitleOf(IHTMLDocument2* doc)
{
    BSTR t = nullptr;
    doc->get_title(&t);
    std::wstring s = t ? t : L"";
    SysFreeString(t);
    return s;
}

std::wstring ContentUrl(IHTMLDocument2* doc)
{
    // The screen is shown in the frame "Editorial_Frame" of the main menu.
    std::wstring u;
    IHTMLFramesCollection2* frames = nullptr;
    if (SUCCEEDED(doc->get_frames(&frames)) && frames)
    {
        VARIANT name, out;
        name.vt = VT_BSTR;
        name.bstrVal = SysAllocString(L"Editorial_Frame");
        VariantInit(&out);
        if (SUCCEEDED(frames->item(&name, &out)) && out.vt == VT_DISPATCH && out.pdispVal)
        {
            IHTMLWindow2* fw = nullptr;
            if (SUCCEEDED(out.pdispVal->QueryInterface(IID_IHTMLWindow2, reinterpret_cast<void**>(&fw))))
            {
                IHTMLDocument2* fd = nullptr;
                if (SUCCEEDED(fw->get_document(&fd)) && fd)
                {
                    BSTR url = nullptr;
                    fd->get_URL(&url);
                    u = url ? url : L"";
                    SysFreeString(url);
                    fd->Release();
                }
                fw->Release();
            }
        }
        VariantClear(&out);
        VariantClear(&name);
        frames->Release();
    }
    size_t at = u.rfind(L'/');
    return at == std::wstring::npos ? u : u.substr(at + 1);
}
}  // namespace

namespace {
struct TourStep
{
    std::wstring verb, arg;
};

std::wstring Escaped(const std::wstring& code)
{
    std::wstring out = L"unescape('";
    for (wchar_t c : code)
    {
        wchar_t hex[8];
        swprintf_s(hex, L"%%u%04X", static_cast<unsigned>(c));
        out += hex;
    }
    return out + L"')";
}

// Evaluates JScript in the screen's frame (inFrame) or the main menu and logs result or error.
void EvalAndLog(IHTMLDocument2* doc, const std::wstring& code, bool inFrame)
{
    std::wstring target = inFrame ? L"document.frames['Editorial_Frame']" : L"window";
    bool ran = RunScript(doc, (L"(function(){var v;try{v='ok '+" + target + L".eval(" + Escaped(code) +
                               L");}catch(e){v='error '+e.number+' '+e.description;}document.title='SBEVAL:'+v;})();").c_str());
    std::wstring title = TitleOf(doc);
    Log("test: %ls -> %ls", code.c_str(), title.rfind(L"SBEVAL:", 0) == 0 ? title.c_str() + 7 : ran ? title.c_str() : L"(script error)");
}

// Test: evaluates `code` in the main menu window and logs the vtable of the COM object it returns
// (slots 0..159), to find the game code behind a property.
const IID IID_NULL_LOCAL = {};
void LogObjectVtable(IHTMLDocument2* doc, const std::wstring& code)
{
    RunScript(doc, (L"try{window.__sbobj=" + code + L";}catch(e){window.__sbobj=null;}").c_str());
    IHTMLWindow2* win = nullptr;
    if (FAILED(doc->get_parentWindow(&win)) || !win) return;
    IDispatch* disp = nullptr;
    DISPID id;
    LPOLESTR name = const_cast<LPOLESTR>(L"__sbobj");
    VARIANT v;
    VariantInit(&v);
    DISPPARAMS none = {};
    if (SUCCEEDED(win->QueryInterface(IID_IDispatch, reinterpret_cast<void**>(&disp))) &&
        SUCCEEDED(disp->GetIDsOfNames(IID_NULL_LOCAL, &name, 1, LOCALE_USER_DEFAULT, &id)) &&
        SUCCEEDED(disp->Invoke(id, IID_NULL_LOCAL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &none, &v, nullptr, nullptr)) &&
        v.vt == VT_DISPATCH && v.pdispVal)
    {
        void** vt = *reinterpret_cast<void***>(v.pdispVal);
        Log("test: vtbl %ls: object %p vtable %p", code.c_str(), v.pdispVal, vt);
        for (int i = 0; i < 160; i += 8)
            Log("test: vtbl [%3d] %p %p %p %p %p %p %p %p", i, vt[i], vt[i + 1], vt[i + 2], vt[i + 3], vt[i + 4], vt[i + 5], vt[i + 6], vt[i + 7]);
    }
    else Log("test: vtbl %ls: no object", code.c_str());
    VariantClear(&v);
    if (disp) disp->Release();
    win->Release();
}

// Test: "memsnap" copies the game's writable image sections; "memdiff <from> <to>" then logs
// every dword (and byte) that changed from <from> to <to>.
std::vector<BYTE> g_snap;
DWORD g_snapStart;
void WritableRange(DWORD* start, DWORD* end)
{
    auto* base = reinterpret_cast<BYTE*>(0x400000);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    *start = 0xFFFFFFFF;
    *end = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
        if (sec[i].Characteristics & IMAGE_SCN_MEM_WRITE)
        {
            DWORD a = 0x400000 + sec[i].VirtualAddress, b = a + sec[i].Misc.VirtualSize;
            if (a < *start) *start = a;
            if (b > *end) *end = b;
        }
}
void MemSnap()
{
    DWORD a, b;
    WritableRange(&a, &b);
    g_snapStart = a;
    g_snap.assign(reinterpret_cast<BYTE*>(a), reinterpret_cast<BYTE*>(b));
    Log("test: memsnap %08lx..%08lx", a, b);
}
void MemDiff(const std::wstring& arg)
{
    int from = 0, to = 0;
    const BYTE* now = reinterpret_cast<const BYTE*>(g_snapStart);
    int found = 0;
    if (swscanf_s(arg.c_str(), L"%d %d", &from, &to) != 2)
    {
        // no values: every changed dword
        for (size_t i = 0; i + 4 <= g_snap.size() && found < 60; i += 4)
        {
            DWORD o = *reinterpret_cast<const DWORD*>(&g_snap[i]), n = *reinterpret_cast<const DWORD*>(now + i);
            if (o != n)
            {
                Log("test: memdiff %08lx %08lx -> %08lx (xor %08lx)", g_snapStart + static_cast<DWORD>(i), o, n, o ^ n);
                found++;
            }
        }
        Log("test: memdiff: %d dwords changed", found);
        return;
    }
    for (size_t i = 0; i + 4 <= g_snap.size() && found < 40; i++)
    {
        if (now[i] == static_cast<BYTE>(to) && g_snap[i] == static_cast<BYTE>(from))
        {
            DWORD o = *reinterpret_cast<const DWORD*>(&g_snap[i]), n = *reinterpret_cast<const DWORD*>(now + i);
            Log("test: memdiff %08lx byte %d -> %d (dword %08lx -> %08lx)", g_snapStart + static_cast<DWORD>(i), from, to, o, n);
            found++;
        }
    }
    Log("test: memdiff %d -> %d: %d places", from, to, found);
}

// Test: "memscan <value>": the first call lists every aligned dword with that value in the
// process's private read-write memory; later calls keep those that now hold the new value.
std::vector<DWORD> g_scan;
bool g_scanStarted;
void MemScan(const std::wstring& arg)
{
    DWORD value = static_cast<DWORD>(_wtoi(arg.c_str()));
    if (!g_scanStarted)
    {
        g_scanStarted = true;
        MEMORY_BASIC_INFORMATION mbi;
        for (BYTE* p = nullptr; VirtualQuery(p, &mbi, sizeof mbi); p = static_cast<BYTE*>(mbi.BaseAddress) + mbi.RegionSize)
        {
            if (mbi.State != MEM_COMMIT || mbi.Protect != PAGE_READWRITE) continue;
            const DWORD* d = static_cast<const DWORD*>(mbi.BaseAddress);
            for (SIZE_T i = 0; i < mbi.RegionSize / 4; i++)
                if (d[i] == value) g_scan.push_back(static_cast<DWORD>(reinterpret_cast<UINT_PTR>(d + i)));
            if (static_cast<BYTE*>(mbi.BaseAddress) + mbi.RegionSize < p) break;
        }
    }
    else
    {
        std::vector<DWORD> keep;
        for (DWORD a : g_scan)
        {
            MEMORY_BASIC_INFORMATION mbi;
            if (VirtualQuery(reinterpret_cast<void*>(static_cast<UINT_PTR>(a)), &mbi, sizeof mbi) && mbi.State == MEM_COMMIT &&
                mbi.Protect == PAGE_READWRITE && *reinterpret_cast<const DWORD*>(static_cast<UINT_PTR>(a)) == value)
                keep.push_back(a);
        }
        g_scan.swap(keep);
    }
    Log("test: memscan %lu: %u places", value, static_cast<unsigned>(g_scan.size()));
    if (g_scan.size() <= 20)
        for (DWORD a : g_scan) Log("test: memscan   %08lx", a);
}

void SaveTourShot(IHTMLDocument2* doc, size_t index, const std::wstring& name)
{
    RunScript(doc, kBrokenImageCheck);
    std::wstring title = TitleOf(doc);
    Log("test: step %u %ls (%ls) broken images %ls", static_cast<unsigned>(index), name.c_str(), ContentUrl(doc).c_str(),
        title.rfind(L"SB:", 0) == 0 ? title.c_str() + 3 : L"(check failed)");
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(GetModuleHandleA("d3d8.dll"), path, MAX_PATH);
    while (n > 0 && path[n - 1] != '\\') n--;
    sprintf_s(path + n, MAX_PATH - n, "menu-%02u-%ls.bmp", static_cast<unsigned>(index), name.c_str());
    CaptureFrontend(path);
}
}  // namespace

// Test automation (STEELBLADES_TEST=menutour), run while the main menu is up. Steps come from
// STEELBLADES_TOUR_FILE (one per line) or STEELBLADES_TOUR=id,id,... (screens to open):
//   nav <id>        open screen <id> (System.GUI.navigate), wait 5 s, check images, save menu-NN-<id>.bmp
//   click <x> <y>   click at 800x600 menu coordinates, wait 2 s, save menu-NN-click.bmp
//   js <code>       evaluate in the screen's frame and log the result; top <code>: in the main menu
//   wait <s>        wait
//   shot <name>     check images and save menu-NN-<name>.bmp
//   memsnap / memdiff <from> <to>   find game data that changed from one byte value to another
//   memscan <value> first: all heap dwords with <value>; then: those of them that now hold <value>
//   watch <hex> [rw] hardware breakpoint: log the code that writes (or reads) that address
//   vtbl <code>     log the vtable of the COM object <code> returns (main menu window)
// The first start asks for a favourite team in a dialog over the menu; the tour closes it
// without choosing (nothing is saved). Lines starting with # are comments.
void FrontendRunTour(IHTMLDocument2* doc)
{
    static std::vector<TourStep> steps;
    static bool loaded;
    static size_t next;
    static DWORD due;
    static int pending;  // 0: start the next step; 1: waiting; 2: waiting, then save a shot
    if (!loaded)
    {
        loaded = true;
        char file[MAX_PATH];
        if (GetEnvironmentVariableA("STEELBLADES_TOUR_FILE", file, MAX_PATH))
        {
            FILE* f = nullptr;
            if (fopen_s(&f, file, "rt") == 0 && f)
            {
                char line[2048];
                while (fgets(line, sizeof line, f))
                {
                    std::string l = line;
                    while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) l.pop_back();
                    if (l.empty() || l[0] == '#') continue;
                    size_t sp = l.find(' ');
                    std::wstring verb(l.begin(), sp == std::string::npos ? l.end() : l.begin() + sp);
                    std::wstring arg = sp == std::string::npos ? L"" : std::wstring(l.begin() + sp + 1, l.end());
                    steps.push_back({verb, arg});
                }
                fclose(f);
            }
            else
                Log("test: tour file %s not readable", file);
        }
        else
        {
            wchar_t list[1024] = L"1,1000,1001,1002,1003,891,1008,1007,111,112,113,886,8887,8889,1000,1101,1000,1102,1000,1110,"
                                 L"1000,1111,1000,1114,1000,1112,1000,1120,1000,1121,1000,1122,1000,1123,1000,1124,1000,1140,1000,1141,1";
            GetEnvironmentVariableW(L"STEELBLADES_TOUR", list, 1024);
            for (wchar_t* ctx = nullptr, *t = wcstok_s(list, L", ", &ctx); t; t = wcstok_s(nullptr, L", ", &ctx))
                steps.push_back({L"nav", t});
        }
        Log("test: menu tour with %u steps", static_cast<unsigned>(steps.size()));
    }
    if (next >= steps.size()) return;
    DWORD now = GetTickCount();
    // The main menu opens its first screen (offline_home) a moment after it reports "complete";
    // a screen opened before that was replaced again. The tour starts 5 s later.
    static DWORD settled;
    if (!settled) settled = now + 5000;
    if (static_cast<int>(now - settled) < 0) return;
    if (pending)
    {
        if (static_cast<int>(now - due) < 0) return;
        if (pending == 2)
        {
            const TourStep& s = steps[next];
            SaveTourShot(doc, next, s.verb == L"nav" ? s.arg : s.verb == L"shot" ? s.arg : s.verb);
        }
        pending = 0;
        if (++next == steps.size()) Log("test: menu tour done");
        return;
    }
    const TourStep& s = steps[next];
    if (s.verb == L"nav")
    {
        bool ok = RunScript(doc, (L"try{System.GUI.dialog.hide();}catch(e){};System.GUI.navigate('" + s.arg + L"');").c_str());
        Log("test: step %u opens screen %ls -> %s", static_cast<unsigned>(next), s.arg.c_str(), ok ? "ok" : "script error");
        pending = 2;
        due = now + 5000;
    }
    else if (s.verb == L"click")
    {
        int x = 0, y = 0;
        HWND ie = VisibleIeServer(g_gameWindow);
        if (ie && swscanf_s(s.arg.c_str(), L"%d %d", &x, &y) == 2)
        {
            int zoom = FrontendZoom();
            LPARAM at = MAKELPARAM(x * zoom / 100, y * zoom / 100);
            PostMessageW(ie, WM_MOUSEMOVE, 0, at);
            PostMessageW(ie, WM_LBUTTONDOWN, MK_LBUTTON, at);
            PostMessageW(ie, WM_LBUTTONUP, 0, at);
        }
        Log("test: step %u click %ls", static_cast<unsigned>(next), s.arg.c_str());
        pending = 2;
        due = now + 2000;
    }
    else if (s.verb == L"js" || s.verb == L"top")
    {
        EvalAndLog(doc, s.arg, s.verb == L"js");
        pending = 1;
        due = now + 1000;
    }
    else if (s.verb == L"watch")
    {
        // "watch scan [rw]": the first heap address the last memscan kept
        DWORD a = wcstoul(s.arg.c_str(), nullptr, 16);
        if (s.arg.rfind(L"scan", 0) == 0)
            for (DWORD c : g_scan)
                if (c >= 0x01000000) { a = c; break; }
        WatchAddress(a, s.arg.find(L"rw") != std::wstring::npos);
        pending = 1;
        due = now + 500;
    }
    else if (s.verb == L"memscan")
    {
        MemScan(s.arg);
        pending = 1;
        due = now + 500;
    }
    else if (s.verb == L"memsnap" || s.verb == L"memdiff")
    {
        if (s.verb == L"memsnap") MemSnap();
        else MemDiff(s.arg);
        pending = 1;
        due = now + 500;
    }
    else if (s.verb == L"vtbl")
    {
        LogObjectVtable(doc, s.arg);
        pending = 1;
        due = now + 500;
    }
    else if (s.verb == L"pad" || s.verb == L"padscript")
    {
        std::string spec;
        for (wchar_t c : s.arg) spec += static_cast<char>(c < 128 ? c : '?');
        if (s.verb == L"pad") TestPadSet(spec.c_str());
        else
        {
            // A relative pad script lies next to the tour file.
            char tour[MAX_PATH] = {};
            if (spec.size() > 1 && spec[1] != ':' && spec[0] != '\\' && spec[0] != '/'
                && GetEnvironmentVariableA("STEELBLADES_TOUR_FILE", tour, MAX_PATH) > 0)
            {
                std::string dir = tour;
                const size_t cut = dir.find_last_of("\\/");
                spec = (cut == std::string::npos ? std::string() : dir.substr(0, cut + 1)) + spec;
            }
            TestPadScript(spec.c_str());
        }
        Log("test: step %u pad %ls", static_cast<unsigned>(next), s.arg.c_str());
        pending = 1;
        due = now;
    }
    else if (s.verb == L"wait")
    {
        pending = 1;
        due = now + static_cast<DWORD>(_wtof(s.arg.c_str()) * 1000);
    }
    else if (s.verb == L"shot")
    {
        pending = 2;
        due = now;
    }
    else
    {
        Log("test: step %u unknown '%ls'", static_cast<unsigned>(next), s.verb.c_str());
        pending = 1;
        due = now;
    }
}
// Scales every visible HTML view of the menu (the pages are laid out for 800x600) with the
// browser's optical zoom, re-applied when a view shows a new page. This runs on the game's UI
// thread several times a second, also during matches, so it must stay cheap: the browser object
// of a view is looked up once (that needs cross-apartment marshalling) and then only its
// current address is compared.
void FrontendApplyZoom(int percent)
{
    if (!g_gameWindow) return;
    InstallHtmlTextSpacing();
    // Forget views that no longer exist.
    for (auto it = g_zoomed.begin(); it != g_zoomed.end();)
    {
        if (IsWindow(it->view))
        {
            ++it;
            continue;
        }
        if (it->browser) it->browser->Release();
        it = g_zoomed.erase(it);
    }
    std::vector<HWND> views;
    EnumChildWindows(g_gameWindow, CollectIeServers, reinterpret_cast<LPARAM>(&views));
    for (HWND v : views)
    {
        if (!IsWindowVisible(v)) continue;
        ZoomState* state = nullptr;
        for (auto& z : g_zoomed)
            if (z.view == v) state = &z;
        if (!state)
        {
            IWebBrowser2* browser = nullptr;
            if (IHTMLDocument2* doc = DocumentOf(v))
            {
                IServiceProvider* sp = nullptr;
                if (SUCCEEDED(doc->QueryInterface(IID_IServiceProvider, reinterpret_cast<void**>(&sp))))
                {
                    sp->QueryService(SID_SWebBrowserApp, IID_IWebBrowser2, reinterpret_cast<void**>(&browser));
                    sp->Release();
                }
                doc->Release();
            }
            if (!browser) continue;
            g_zoomed.push_back({v, browser, L"", 0});
            state = &g_zoomed.back();
        }
        BSTR url = nullptr;
        state->browser->get_LocationURL(&url);
        std::wstring u = url ? url : L"";
        SysFreeString(url);
        if (state->url == u && state->percent == percent) continue;
        VARIANT in;
        in.vt = VT_I4;
        in.lVal = percent;
        HRESULT hr = state->browser->ExecWB(static_cast<OLECMDID>(63) /* OLECMDID_OPTICAL_ZOOM */, OLECMDEXECOPT_DONTPROMPTUSER, &in, nullptr);
        Log("frontend: zoom %d%% on view %p (%ls) -> %08lx", percent, v, u.c_str(), hr);
        if (SUCCEEDED(hr))
        {
            state->url = u;
            state->percent = percent;
        }
        IDispatch* page = nullptr;
        if (SUCCEEDED(state->browser->get_Document(&page)) && page)
        {
            IHTMLDocument2* doc = nullptr;
            if (SUCCEEDED(page->QueryInterface(IID_IHTMLDocument2, reinterpret_cast<void**>(&doc))) && doc)
            {
                LogMenuEngine(doc);
                doc->Release();
            }
            page->Release();
        }
    }
}

// Test (STEELBLADES_SKIPKEY_TEST=<seconds>): <seconds> after start, the skip that Esc, Space,
// Enter, a click or a pad button trigger (no real input).
DWORD WINAPI SkipKeyTest(LPVOID p)
{
    Sleep(static_cast<DWORD>(reinterpret_cast<UINT_PTR>(p)) * 1000);
    HWND view = g_gameWindow ? VisibleIeServer(g_gameWindow) : nullptr;
    Log("test: skip key on the menu page %p", view);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    FrontendSkipIntro();
    CoUninitialize();
    return 0;
}

void InstallFrontendTools(HINSTANCE dll)
{
    g_htmlGetObject = RegisterWindowMessageA("WM_HTML_GETOBJECT");
    char skip[8];
    if (GetEnvironmentVariableA("STEELBLADES_SKIPKEY_TEST", skip, sizeof skip))
        CloseHandle(CreateThread(nullptr, 0, SkipKeyTest, reinterpret_cast<LPVOID>(static_cast<UINT_PTR>(atoi(skip))), 0, nullptr));
    if (!GetEnvironmentVariableA("STEELBLADES_CAPTURE_FRONTEND", nullptr, 0)) return;
    DWORD n = GetModuleFileNameA(dll, g_capturePath, MAX_PATH);
    while (n > 0 && g_capturePath[n - 1] != '\\') n--;
    g_capturePath[n] = 0;
    strcat_s(g_capturePath, "steelblades-frontend.bmp");
}

// The game's first-start defaults (USER\USER.LOG) give every joystick a broken assignment: the analog
// settings (0.7, 0.35 ...) land where the button numbers belong, so Pass, Shoot and Pause have no
// button (fourth player test: only skating worked, the pre-match intro could not be skipped). Only
// "Default" in the controller settings repaired it. Once the main menu is up, every joystick
// without Pass, Shoot or Pause gets the game's own default assignment (DefaultInputDeviceConfig,
// as that button does) and it is saved. Assignments the player made are left alone.
const wchar_t kRepairPadConfig[] =
    L"(function(){var t=document.title,v;try{"
    L"var di=window.external.GameInterface.DeviceInterface,d={keyboard:0},r=[];"
    L"for(var i=1;i<=6;i++){d['joystick'+i]=0;d['joystick'+i+'Name']='';}"
    L"di.GetInputDevices(d);"
    L"for(var i=1;i<=6;i++){var n=d['joystick'+i+'Name'];if(!n)continue;"
    L"var c={};for(var k=1;k<=11;k++)c['Action'+k]='';di.GetInputDeviceConfig(i,c);"
    L"if(c.Action1===''||c.Action3===''||c.Action5===''){di.DefaultInputDeviceConfig(i);di.SaveInputDeviceConfig(i);"
    L"var e={};for(var k=1;k<=11;k++)e['Action'+k]='';di.GetInputDeviceConfig(i,e);"
    L"r.push(n+': '+[c.Action1,c.Action2,c.Action3,c.Action4,c.Action5].join(',')+' -> '+[e.Action1,e.Action2,e.Action3,e.Action4,e.Action5].join(','));}"
    L"else r.push(n+' ok');}"
    L"v=r.join('; ')||'no joysticks';}catch(e){v='error '+e.description;}"
    L"document.title='SBPAD:'+v;window.sbTitle=t;})();";

void FrontendRepairPadConfig(IHTMLDocument2* doc)
{
    if (!RunScript(doc, kRepairPadConfig))
    {
        Log("input: pad assignment check could not run");
        return;
    }
    std::wstring title = TitleOf(doc);
    Log("input: pad assignment check: %ls", title.rfind(L"SBPAD:", 0) == 0 ? title.c_str() + 6 : title.c_str());
    RunScript(doc, L"try{document.title=window.sbTitle;}catch(e){}");
}

// Test automation (STEELBLADES_TEST=faststart): once the main menu is up, open EA's developer
// page faststart.html, which starts an exhibition game with random teams right away.
// Steel Blades: the launcher's rules go onto the game's settings object once the main menu is
// up and the game's interface is ready (it is not yet when the page has just loaded).
void ApplySteelBladesRules()
{
    static int tries = 0;
    static DWORD last = 0;
    if (tries < 0 || tries >= 60 || !g_gameWindow || GetTickCount() - last < 500) return;
    last = GetTickCount();
    std::wstring rules = SteelBladesRulesScript();
    if (rules.empty())
    {
        tries = -1;
        return;
    }
    HWND ie = VisibleIeServer(g_gameWindow);
    IHTMLDocument2* doc = ie ? DocumentOf(ie) : nullptr;
    if (!doc) return;
    BSTR url = nullptr, ready = nullptr;
    doc->get_URL(&url);
    doc->get_readyState(&ready);
    if (url && wcsstr(url, L"main_menu.html") && ready && wcscmp(ready, L"complete") == 0)
    {
        tries++;
        bool ran = RunScript(doc, rules.c_str());
        std::wstring title = TitleOf(doc);
        RunScript(doc, L"try{document.title=window.sbTitle;}catch(e){}");
        bool ok = ran && title.rfind(L"SBRULES:", 0) == 0 && title.rfind(L"SBRULES:error", 0) != 0;
        if (ok || tries >= 60)
        {
            Log("rules: Steel Blades rules from the launcher: %ls", title.rfind(L"SBRULES:", 0) == 0 ? title.c_str() + 8 : L"(script did not run)");
            if (ok) tries = -1;
        }
    }
    SysFreeString(url);
    SysFreeString(ready);
    doc->Release();
}

// A string property of a document's window (set by a script before), or "" if there is none.
std::wstring WindowString(IHTMLDocument2* doc, const wchar_t* property)
{
    std::wstring out;
    IHTMLWindow2* win = nullptr;
    IDispatchEx* ex = nullptr;
    if (SUCCEEDED(doc->get_parentWindow(&win)) && win && SUCCEEDED(win->QueryInterface(IID_IDispatchEx, reinterpret_cast<void**>(&ex))) && ex)
    {
        BSTR name = SysAllocString(property);
        DISPID id;
        if (SUCCEEDED(ex->GetDispID(name, fdexNameCaseSensitive, &id)))
        {
            DISPPARAMS none = {};
            VARIANT r;
            VariantInit(&r);
            if (SUCCEEDED(ex->InvokeEx(id, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &none, &r, nullptr, nullptr)) && r.vt == VT_BSTR && r.bstrVal)
                out = r.bstrVal;
            VariantClear(&r);
        }
        SysFreeString(name);
    }
    if (ex) ex->Release();
    if (win) win->Release();
    return out;
}

// Steel Blades fight display: the match's teams (logo files and names) from the game's data
// interface, as the loading page gets them (GetTeamInfo 0 = home, 1 = away). Called when the game
// photographs the loading page for the loading screen (display.cpp): the pages are gone once the
// match runs.
void FrontendReadMatchTeams()
{
    if (!FightWantsTeams() || !g_gameWindow) return;
    std::vector<HWND> views;
    EnumChildWindows(g_gameWindow, CollectIeServers, reinterpret_cast<LPARAM>(&views));
    std::wstring result;
    for (HWND v : views)
    {
        IHTMLDocument2* doc = DocumentOf(v);
        if (!doc) continue;
        RunScript(doc,
            L"(function(){var r='';try{var g=window.external.GameInterface.LeagueServerInterface.LeagueDispatch.ProviderInterface.GameDataInterface;"
            L"function T(){this.Name='';this.FullName='';this.ArenaName='';this.CityName='';this.sArenaFile='';this.sLogoFile='';this.Overall=0;this.ArtID=-1;}"
            L"var h=new T(),a=new T();g.GetTeamInfo(0,h);g.GetTeamInfo(1,a);"
            L"r='ok|'+h.sLogoFile+'|'+a.sLogoFile+'|'+h.FullName+'|'+a.FullName;}catch(e){r='error '+e.description;}window.SbTeams=r;})();");
        result = WindowString(doc, L"SbTeams");
        doc->Release();
        if (result.rfind(L"ok|", 0) == 0) break;
    }
    if (result.rfind(L"ok|", 0) != 0)
    {
        Log("fight: teams not readable (%ls, %zu views)", result.empty() ? L"no answer" : result.c_str(), views.size());
        FightSetTeams(L"", L"", L"?", L"?");  // no logos rather than the last match's
        return;
    }
    std::vector<std::wstring> parts;
    size_t from = 3;
    for (;;)
    {
        size_t bar = result.find(L'|', from);
        parts.push_back(result.substr(from, bar == std::wstring::npos ? std::wstring::npos : bar - from));
        if (bar == std::wstring::npos) break;
        from = bar + 1;
    }
    parts.resize(4);
    FightSetTeams(parts[0].c_str(), parts[1].c_str(), parts[2].c_str(), parts[3].c_str());
}

void FrontendRunTest()
{
    ApplySteelBladesRules();
    static bool padsChecked = false;
    if (!padsChecked && g_gameWindow)
    {
        HWND ie = VisibleIeServer(g_gameWindow);
        if (IHTMLDocument2* doc = ie ? DocumentOf(ie) : nullptr)
        {
            BSTR url = nullptr, ready = nullptr;
            doc->get_URL(&url);
            doc->get_readyState(&ready);
            if (url && wcsstr(url, L"main_menu.html") && ready && wcscmp(ready, L"complete") == 0)
            {
                padsChecked = true;
                FrontendRepairPadConfig(doc);
                TraceInstall();  // test only (STEELBLADES_TRACE); the debug registers do not survive the start

            }
            SysFreeString(url);
            SysFreeString(ready);
            doc->Release();
        }
    }
    static int state = -1;
    if (state == -1)
    {
        char value[32] = {};
        bool test = GetEnvironmentVariableA("STEELBLADES_TEST", value, sizeof value) != 0;
        state = test && _stricmp(value, "faststart") == 0 ? 0 : test && _stricmp(value, "menutour") == 0 ? 3 : 2;
    }
    if (state == 3 && g_gameWindow)
    {
        HWND ie = VisibleIeServer(g_gameWindow);
        IHTMLDocument2* doc = ie ? DocumentOf(ie) : nullptr;
        if (!doc) return;
        BSTR url = nullptr, ready = nullptr;
        doc->get_URL(&url);
        doc->get_readyState(&ready);
        if (url && wcsstr(url, L"main_menu.html") && ready && wcscmp(ready, L"complete") == 0) FrontendRunTour(doc);
        SysFreeString(url);
        SysFreeString(ready);
        doc->Release();
        return;
    }
    if (state != 0 || !g_gameWindow) return;
    HWND ie = VisibleIeServer(g_gameWindow);
    IHTMLDocument2* doc = ie ? DocumentOf(ie) : nullptr;
    if (!doc) return;
    BSTR url = nullptr, ready = nullptr;
    doc->get_URL(&url);
    doc->get_readyState(&ready);
    bool atMenu = url && wcsstr(url, L"main_menu.html") && ready && wcscmp(ready, L"complete") == 0;
    SysFreeString(url);
    SysFreeString(ready);
    IHTMLWindow2* win = nullptr;
    if (atMenu && SUCCEEDED(doc->get_parentWindow(&win)) && win)
    {
        BSTR code = SysAllocString(L"location.href='../../nhl/html/faststart.html';");
        BSTR lang = SysAllocString(L"JScript");
        VARIANT result;
        VariantInit(&result);
        HRESULT hr = win->execScript(code, lang, &result);
        Log("test: main menu reached, starting faststart -> %08lx", hr);
        VariantClear(&result);
        SysFreeString(code);
        SysFreeString(lang);
        win->Release();
        state = 1;
    }
    doc->Release();
}

// True while the HTML front end (a menu, the start sequence) is on screen, not a match.
bool FrontendMenuVisible()
{
    return g_gameWindow && IsWindowVisible(g_gameWindow) && VisibleIeServer(g_gameWindow) != nullptr;
}

// Pad Start on the game setup screen (controller assignment): like the Play button at the
// bottom right. The page itself ignores Enter. Returns true if Play was pressed.
bool FrontendStartButton()
{
    HWND view = g_gameWindow ? VisibleIeServer(g_gameWindow) : nullptr;
    if (!view) return false;
    IHTMLDocument2* doc = DocumentOf(view);
    if (!doc) return false;
    // the setup page (in a frame) has the controller icons (controller_0); its Play button
    // (playNow_btn of the frame work) calls the page's OnReadyGame
    bool ran = RunScript(doc,
        L"(function(){function has(w,id){try{if(w.document.getElementById(id))return w;"
        L"for(var i=0;i<w.frames.length;i++){var r=has(w.frames[i],id);if(r)return r;}}catch(e){}return null;}"
        L"var setup=has(window,'controller_0');"
        L"window.SbStartPlay=0;"
        L"if(setup&&typeof setup.OnReadyGame=='function'){setup.OnReadyGame();window.SbStartPlay=1;}})();");
    bool played = false;
    if (ran)
    {
        IHTMLWindow2* win = nullptr;
        IDispatchEx* ex = nullptr;
        if (SUCCEEDED(doc->get_parentWindow(&win)) && win && SUCCEEDED(win->QueryInterface(IID_IDispatchEx, reinterpret_cast<void**>(&ex))) && ex)
        {
            BSTR name = SysAllocString(L"SbStartPlay");
            DISPID id;
            if (SUCCEEDED(ex->GetDispID(name, fdexNameCaseSensitive, &id)))
            {
                DISPPARAMS none = {};
                VARIANT r;
                VariantInit(&r);
                if (SUCCEEDED(ex->InvokeEx(id, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &none, &r, nullptr, nullptr)))
                    played = (r.vt == VT_I4 && r.lVal == 1);
                VariantClear(&r);
            }
            SysFreeString(name);
        }
        if (ex) ex->Release();
        if (win) win->Release();
    }
    doc->Release();
    if (played) Log("frontend: Start on the game setup screen -> Play");
    return played;
}

// Skips the start sequence (intro movie, license, title, cameo clip) if one of its pages is on
// screen: calls SbSkipIntro(), which the profile adds to these pages (ProfileOverlay.cs). Called
// on Esc, Space, Enter, a click or a pad button, so skipping does not depend on keyboard focus
// inside the page (the movie control can hold it). Returns true if a start page was skipped.
bool FrontendSkipIntro()
{
    HWND view = g_gameWindow ? VisibleIeServer(g_gameWindow) : nullptr;
    if (!view) return false;
    IHTMLDocument2* doc = DocumentOf(view);
    if (!doc)
    {
        Log("frontend: skip: no document for %p", view);
        return false;
    }
    bool skipped = false;
    BSTR url = nullptr;
    if (SUCCEEDED(doc->get_URL(&url)) && url)
    {
        static const wchar_t* const pages[] = {L"/intro.html", L"/license.html", L"/title.html", L"/sting.html"};
        std::wstring u = L"/" + std::wstring(url);  // may be relative, with backslashes
        for (auto& c : u) c = c == 0x5C ? L'/' : static_cast<wchar_t>(towlower(c));
        for (const wchar_t* p : pages)
            if (u.size() > wcslen(p) && u.compare(u.size() - wcslen(p), wcslen(p), p) == 0)
            {
                skipped = RunScript(doc, L"if (typeof SbSkipIntro == 'function') SbSkipIntro();");
                Log("frontend: start sequence skipped at %ls -> %d", p + 1, skipped ? 1 : 0);
                break;
            }
    }
    SysFreeString(url);
    doc->Release();
    return skipped;
}
