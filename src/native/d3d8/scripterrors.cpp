// Script errors of the HTML menu go into the log.
//
// The menu pages run in EA's browser engine (BrowserEngine_pc_z.dll), which hosts the Internet
// Explorer control ("Shell.Explorer") with ATL's host window. On a script error the control asks its
// host to show the error (IOleCommandTarget::Exec, CGID_DocHostCommandHandler,
// OLECMDID_SHOWSCRIPTERROR). ATL's host has no command target, so Internet Explorer showed its own
// "Script Error" dialog: it took the focus from the game ("game deactivated" in the log), and the log
// said nothing about the error (player report, 1.1.2 at 3840x2160: line 301 of eahtml_button.htc).
//
// The host now answers that question: the error is written to the log with file, line, character,
// code and message, and the page's scripts go on running (the answer "yes" of the dialog). Every other
// command stays unsupported, as before. The same error is logged three times, then only counted.
// How: the Internet Explorer control is created through CoCreateInstance (import of the browser
// engine); before it gets its host (IOleObject::SetClientSite) the host's QueryInterface hands out a
// small command target when it is asked for IOleCommandTarget, which it does not have itself. The
// browser asks for it through other interfaces of the host (IDocHostUIHandler, ...), each with its own
// QueryInterface, so every interface of the host is wrapped as it is handed out.
// Tested (tools/tours/scripterror-*.tour): errors from a page timer and from an .htc, unhandled and
// delayed; 1.1.2's d3d8.dll shows the window for both, this one logs them and shows none.
#include "d3d8impl.h"
#include <exdisp.h>
#include <mshtml.h>
#include <mshtmhst.h>
#include <docobj.h>
#include <string>
#include <map>

namespace {
const IID kNoIid = {};
const CLSID kClsidWebBrowser = {0x8856F961, 0x340A, 0x11D0, {0xA9, 0x6B, 0x00, 0xC0, 0x4F, 0xD7, 0x05, 0xA2}};

decltype(&CoCreateInstance) g_gameCoCreate;    // nhl2004.exe's import
decltype(&CoCreateInstance) g_engineCoCreate;  // BrowserEngine_pc_z.dll's import
bool g_enginePatched;

using QueryInterfaceFn = HRESULT(STDMETHODCALLTYPE*)(IUnknown*, REFIID, void**);
using SetClientSiteFn = HRESULT(STDMETHODCALLTYPE*)(IOleObject*, IOleClientSite*);
SetClientSiteFn g_setClientSite;
void** g_controlVtable;

// Host classes whose QueryInterface is wrapped (one in practice: ATL's CAxHostWindow).
struct SiteClass
{
    void** vtable;
    QueryInterfaceFn queryInterface;
};
SiteClass g_sites[32];
int g_siteCount;
CRITICAL_SECTION g_lock;

bool WriteVtableSlot(void** slot, void* value)
{
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return false;
    *slot = value;
    VirtualProtect(slot, sizeof(void*), old, &old);
    FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));
    return true;
}

// The vtable lies in a module image (not a COM proxy or a heap object).
bool InImage(const void* p)
{
    MEMORY_BASIC_INFORMATION mbi;
    return VirtualQuery(p, &mbi, sizeof mbi) && mbi.Type == MEM_IMAGE;
}

std::wstring Property(IDispatch* object, const wchar_t* name)
{
    DISPID id;
    LPOLESTR n = const_cast<LPOLESTR>(name);
    if (FAILED(object->GetIDsOfNames(kNoIid, &n, 1, LOCALE_USER_DEFAULT, &id))) return L"?";
    DISPPARAMS none = {};
    VARIANT v;
    VariantInit(&v);
    if (FAILED(object->Invoke(id, kNoIid, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &none, &v, nullptr, nullptr))) return L"?";
    std::wstring text;
    if (v.vt == VT_I4 || v.vt == VT_INT)
        text = std::to_wstring(v.lVal);
    else if (SUCCEEDED(VariantChangeType(&v, &v, 0, VT_BSTR)) && v.bstrVal)
        text = v.bstrVal;
    VariantClear(&v);
    return text;
}

// A file of the profile as "fe/..." (the log is shared by players; the install path says nothing).
std::wstring ShortUrl(std::wstring url)
{
    for (auto& c : url)
        if (c == L'\\') c = L'/';
    std::wstring lower = url;
    for (auto& c : lower) c = static_cast<wchar_t>(towlower(c));
    size_t at = lower.rfind(L"/game/fe/");
    if (at != std::wstring::npos) return url.substr(at + 6);
    at = lower.find(L"/fe/");
    return at != std::wstring::npos ? url.substr(at + 1) : url;
}

// One line per error. The same error (file, line, character, message) is logged three times and
// then only counted, so a script that fails on every frame or timer tick does not fill the log; after
// 50 different errors nothing more is logged.
void LogScriptError(VARIANT* in)
{
    IHTMLDocument2* doc = nullptr;
    if (in && in->vt == VT_UNKNOWN && in->punkVal)
        in->punkVal->QueryInterface(IID_IHTMLDocument2, reinterpret_cast<void**>(&doc));
    IHTMLWindow2* window = nullptr;
    IHTMLEventObj* event = nullptr;
    IDispatch* details = nullptr;
    if (doc && SUCCEEDED(doc->get_parentWindow(&window)) && window && SUCCEEDED(window->get_event(&event)) && event)
        event->QueryInterface(IID_IDispatch, reinterpret_cast<void**>(&details));
    wchar_t line[1024];
    if (details)
    {
        std::wstring url = Property(details, L"errorUrl");
        if (url.empty() || url == L"?")
        {
            BSTR page = nullptr;
            if (SUCCEEDED(doc->get_URL(&page)) && page) url = page;
            SysFreeString(page);
        }
        long code = 0;
        std::wstring codeText = Property(details, L"errorCode");
        if (!codeText.empty() && codeText != L"?") code = wcstol(codeText.c_str(), nullptr, 10);
        swprintf_s(line, L"%ls line %ls char %ls: %ls (code %08lx)", ShortUrl(url).c_str(), Property(details, L"errorLine").c_str(),
                   Property(details, L"errorCharacter").c_str(), Property(details, L"errorMessage").c_str(), static_cast<unsigned long>(code));
    }
    else
        wcscpy_s(line, L"(no details from the page)");
    if (details) details->Release();
    if (event) event->Release();
    if (window) window->Release();
    if (doc) doc->Release();

    static std::map<std::wstring, int> seen;
    int& count = seen[line];
    count++;
    if (count == 1 && seen.size() > 50)
    {
        if (seen.size() == 51) Log("script error: more than 50 different errors, no longer logged");
        return;
    }
    if (count <= 3)
        Log("script error: %ls%s", line, count == 3 ? " [3rd time, further repeats are only counted]" : "");
    else if (count == 10 || count == 100 || count == 1000 || count % 10000 == 0)
        Log("script error: repeated %d times: %ls", count, line);
}

// The command target handed out for the host. It has no identity of its own: anything but
// IOleCommandTarget is asked of the host (weak pointer: the control drops this object before its host).
struct CommandTarget : IOleCommandTarget
{
    IUnknown* site;
    LONG refs;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv) return E_POINTER;
        if (riid == IID_IOleCommandTarget)
        {
            *ppv = static_cast<IOleCommandTarget*>(this);
            AddRef();
            return S_OK;
        }
        return site->QueryInterface(riid, ppv);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs)); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        LONG n = InterlockedDecrement(&refs);
        if (n == 0) delete this;
        return static_cast<ULONG>(n);
    }
    HRESULT STDMETHODCALLTYPE QueryStatus(const GUID* group, ULONG count, OLECMD* cmds, OLECMDTEXT*) override
    {
        for (ULONG i = 0; cmds && i < count; i++) cmds[i].cmdf = 0;
        return group ? OLECMDERR_E_UNKNOWNGROUP : OLECMDERR_E_NOTSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE Exec(const GUID* group, DWORD id, DWORD, VARIANT* in, VARIANT* out) override
    {
        if (group && *group == CGID_DocHostCommandHandler && id == OLECMDID_SHOWSCRIPTERROR)
        {
            LogScriptError(in);
            if (out)
            {
                VariantClear(out);
                out->vt = VT_BOOL;
                out->boolVal = VARIANT_TRUE;  // keep running the page's scripts
            }
            return S_OK;
        }
        if (group && *group == CGID_DocHostCommandHandler) return OLECMDERR_E_NOTSUPPORTED;
        return group ? OLECMDERR_E_UNKNOWNGROUP : OLECMDERR_E_NOTSUPPORTED;
    }
};

bool WrapVtable(void** vtable);

HRESULT STDMETHODCALLTYPE SiteQueryInterface(IUnknown* self, REFIID riid, void** ppv)
{
    void** vtable = *reinterpret_cast<void***>(self);
    QueryInterfaceFn original = nullptr;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < g_siteCount; i++)
        if (g_sites[i].vtable == vtable) original = g_sites[i].queryInterface;
    LeaveCriticalSection(&g_lock);
    if (!original) return E_NOINTERFACE;  // not reached: only wrapped vtables lead here
    HRESULT hr = original(self, riid, ppv);
    if (hr == E_NOINTERFACE && ppv && riid == IID_IOleCommandTarget)
    {
        auto* target = new (std::nothrow) CommandTarget{};
        if (!target) return hr;
        target->site = self;
        target->refs = 1;
        *ppv = static_cast<IOleCommandTarget*>(target);
        return S_OK;
    }
    // The browser keeps other interfaces of the host (IDocHostUIHandler, IOleInPlaceSite, ...) and
    // asks those for the command target, each through its own vtable with its own QueryInterface
    // (an adjustor thunk of the class). Every interface of the same object is wrapped as it is handed out.
    if (SUCCEEDED(hr) && ppv && *ppv && riid != IID_IUnknown)
    {
        void** other = *reinterpret_cast<void***>(*ppv);
        if (other != vtable && other[0] != reinterpret_cast<void*>(&SiteQueryInterface) && InImage(other))
        {
            IUnknown* a = nullptr;
            IUnknown* b = nullptr;
            if (SUCCEEDED(self->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&a))) &&
                SUCCEEDED(static_cast<IUnknown*>(*ppv)->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&b))) && a == b)
                WrapVtable(other);
            if (a) a->Release();
            if (b) b->Release();
        }
    }
    return hr;
}

bool WrapVtable(void** vtable)
{
    if (!InImage(vtable)) return false;
    bool wrapped = false;
    EnterCriticalSection(&g_lock);
    bool known = false;
    for (int i = 0; i < g_siteCount; i++)
        if (g_sites[i].vtable == vtable) known = true;
    if (!known && g_siteCount < static_cast<int>(sizeof g_sites / sizeof g_sites[0]) && vtable[0] != reinterpret_cast<void*>(&SiteQueryInterface))
    {
        g_sites[g_siteCount] = {vtable, reinterpret_cast<QueryInterfaceFn>(vtable[0])};
        if (WriteVtableSlot(&vtable[0], reinterpret_cast<void*>(&SiteQueryInterface)))
        {
            g_siteCount++;
            wrapped = true;
        }
    }
    LeaveCriticalSection(&g_lock);
    return wrapped;
}

void WrapSite(IOleClientSite* site)
{
    void** vtable = *reinterpret_cast<void***>(site);
    if (WrapVtable(vtable)) Log("script errors: logged for the menu's browser host (vtable %p)", vtable);
}

HRESULT STDMETHODCALLTYPE HookSetClientSite(IOleObject* self, IOleClientSite* site)
{
    if (site)
    {
        // Only if the host has no command target of its own.
        IOleCommandTarget* own = nullptr;
        if (FAILED(site->QueryInterface(IID_IOleCommandTarget, reinterpret_cast<void**>(&own))))
            WrapSite(site);
        else if (own)
            own->Release();
    }
    return g_setClientSite(self, site);
}

void WatchControl(IUnknown* control)
{
    IOleObject* object = nullptr;
    if (!control || FAILED(control->QueryInterface(IID_IOleObject, reinterpret_cast<void**>(&object))) || !object) return;
    void** vtable = *reinterpret_cast<void***>(object);
    EnterCriticalSection(&g_lock);
    if (!g_controlVtable && InImage(vtable))
    {
        g_setClientSite = reinterpret_cast<SetClientSiteFn>(vtable[3]);  // IOleObject::SetClientSite
        if (WriteVtableSlot(&vtable[3], reinterpret_cast<void*>(&HookSetClientSite)))
            g_controlVtable = vtable;
        else
            g_setClientSite = nullptr;
    }
    LeaveCriticalSection(&g_lock);
    object->Release();
}

HRESULT WINAPI EngineCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID riid, LPVOID* ppv)
{
    HRESULT hr = g_engineCoCreate(clsid, outer, context, riid, ppv);
    if (SUCCEEDED(hr) && ppv && *ppv && clsid == kClsidWebBrowser)
        WatchControl(static_cast<IUnknown*>(*ppv));
    return hr;
}

void PatchEngine()
{
    if (g_enginePatched) return;
    HMODULE engine = GetModuleHandleA("BrowserEngine_pc_z.dll");
    if (!engine) return;
    g_enginePatched = true;
    void* original = nullptr;
    if (PatchModuleImport(engine, "ole32.dll", "CoCreateInstance", reinterpret_cast<void*>(&EngineCoCreateInstance), &original))
        g_engineCoCreate = reinterpret_cast<decltype(&CoCreateInstance)>(original);
    else
        Log("script errors: CoCreateInstance import of the browser engine not found, errors are not logged");
}

// The browser engine is loaded when the game creates its first menu view (CoCreateInstance of
// FEBrowserEngine); its own imports are patched right then, before it creates the browser control.
HRESULT WINAPI GameCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID riid, LPVOID* ppv)
{
    HRESULT hr = g_gameCoCreate(clsid, outer, context, riid, ppv);
    PatchEngine();
    if (SUCCEEDED(hr) && ppv && *ppv && clsid == kClsidWebBrowser)
        WatchControl(static_cast<IUnknown*>(*ppv));
    return hr;
}
}  // namespace

void InstallScriptErrorLog()
{
    InitializeCriticalSection(&g_lock);
    void* original = nullptr;
    if (PatchGameImport("ole32.dll", "CoCreateInstance", reinterpret_cast<void*>(&GameCoCreateInstance), &original))
        g_gameCoCreate = reinterpret_cast<decltype(&CoCreateInstance)>(original);
    else
        Log("script errors: CoCreateInstance import not found, errors are not logged");
}
