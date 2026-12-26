// Steel Blades d3d8.dll: the game window on modern displays.
//
// NHL 2004 opens an 800x600 window for its HTML menu and switches the display mode for matches.
// Steel Blades keeps one borderless window that covers the whole monitor instead (no mode
// switches, works at any resolution up to 4K). The menu pages, laid out for 800x600, are shown
// in a centred 4:3 area and scaled with the browser's optical zoom, so text stays sharp; the
// rest of the screen is black.
//
// Settings: steelblades.ini next to the DLL
//   [display]
//   fullscreen=1     0 = keep the original window
//   vsync=1          wait for the display refresh (no tearing)
//   widescreen=1     matches fill the whole monitor (Hor+: the original vertical view, more to
//                    the sides; HUD keeps its 4:3 proportions in the centre); 0 = original 4:3
//   width=0 height=0 render size of matches; 0 = the monitor's size (4:3 part of it without
//                    widescreen)
//   fps=0            frame limit (e.g. 60); 0 = none besides vsync. Paced with a high-resolution
//                    timer, so frames leave at even intervals also without vsync
#include "d3d8impl.h"
#include <vector>
#include <intrin.h>
#include <algorithm>

namespace
{
bool g_fullscreen = true;
bool g_vsync = true;
bool g_widescreen = true;
UINT g_fps;
int g_labelScale;  // [display] labelscale in percent, 0 = automatic
HANDLE g_paceTimer;
LARGE_INTEGER g_paceFreq, g_paceNext;
UINT g_gameWidth, g_gameHeight;
HWND g_game;
WNDPROC g_gameProc;
std::vector<std::pair<HWND, WNDPROC>> g_hosts;  // subclassed AtlAxWin7 children (menu views)
decltype(&CreateWindowExA) g_createWindowExA;
decltype(&ShowWindow) g_showWindow;
constexpr UINT WM_SB_FILL_MONITOR = WM_APP + 0x5B2;
constexpr UINT_PTR kTimer = 0x5B1D;
DWORD g_captureMs, g_lastCapture;
RECT g_content;  // menu area in client coordinates
int g_zoom = 100;

RECT PrimaryMonitor()
{
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    return mi.rcMonitor;
}

RECT MonitorOf(HWND hwnd)
{
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
    return mi.rcMonitor;
}

void ComputeContent(int cw, int ch)
{
    // Largest whole-percent zoom at which 800x600 fits.
    int zoom = (std::min)(cw * 100 / 800, ch * 100 / 600);
    if (zoom < 10) zoom = 10;
    int w = 800 * zoom / 100, h = 600 * zoom / 100;
    g_zoom = zoom;
    g_content = {(cw - w) / 2, (ch - h) / 2, (cw - w) / 2 + w, (ch - h) / 2 + h};
}

LRESULT CALLBACK HostProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    WNDPROC original = nullptr;
    for (auto& h : g_hosts)
        if (h.first == hwnd) original = h.second;
    if (msg == WM_WINDOWPOSCHANGING && g_fullscreen)
    {
        auto* pos = reinterpret_cast<WINDOWPOS*>(lp);
        pos->x = g_content.left;
        pos->y = g_content.top;
        pos->cx = g_content.right - g_content.left;
        pos->cy = g_content.bottom - g_content.top;
        pos->flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
    }
    if (msg == WM_NCDESTROY)
    {
        LRESULT r = CallWindowProcW(original, hwnd, msg, wp, lp);
        for (auto it = g_hosts.begin(); it != g_hosts.end(); ++it)
            if (it->first == hwnd)
            {
                g_hosts.erase(it);
                break;
            }
        return r;
    }
    return CallWindowProcW(original, hwnd, msg, wp, lp);
}

void Layout()
{
    if (!g_fullscreen) return;
    RECT client;
    GetClientRect(g_game, &client);
    ComputeContent(client.right, client.bottom);
    for (HWND c = GetWindow(g_game, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
    {
        char cls[32];
        if (!GetClassNameA(c, cls, sizeof cls) || strncmp(cls, "AtlAxWin", 8) != 0) continue;
        bool known = false;
        for (auto& h : g_hosts)
            if (h.first == c) known = true;
        if (!known)
        {
            auto proc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(c, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&HostProc)));
            g_hosts.emplace_back(c, proc);
        }
        RECT r;
        GetWindowRect(c, &r);
        MapWindowPoints(nullptr, g_game, reinterpret_cast<POINT*>(&r), 2);
        if (!EqualRect(&r, &g_content))
            SetWindowPos(c, nullptr, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE);  // HostProc supplies the rectangle
    }
    FrontendApplyZoom(g_zoom);
}

constexpr LONG kFullscreenStyle = WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;

LRESULT CALLBACK GameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_WINDOWPOSCHANGING:
        if (g_fullscreen)
        {
            auto* pos = reinterpret_cast<WINDOWPOS*>(lp);
            if (!IsIconic(hwnd))
            {
                RECT m = MonitorOf(hwnd);
                pos->x = m.left;
                pos->y = m.top;
                pos->cx = m.right - m.left;
                pos->cy = m.bottom - m.top;
                pos->flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
            }
        }
        break;
    case WM_STYLECHANGING:
        if (g_fullscreen && wp == static_cast<WPARAM>(GWL_STYLE))
        {
            auto* st = reinterpret_cast<STYLESTRUCT*>(lp);
            st->styleNew = (st->styleNew & (WS_VISIBLE | WS_MINIMIZE | WS_DISABLED)) | kFullscreenStyle;
        }
        else if (g_fullscreen && wp == static_cast<WPARAM>(GWL_EXSTYLE))
        {
            auto* st = reinterpret_cast<STYLESTRUCT*>(lp);
            st->styleNew &= ~(WS_EX_CLIENTEDGE | WS_EX_WINDOWEDGE | WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE);
        }
        break;
    case WM_ERASEBKGND:
        if (g_fullscreen)
        {
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            return 1;
        }
        break;
    case WM_GETMINMAXINFO:
        if (g_fullscreen)
        {
            // The window may cover the whole monitor, whatever the game's own limits are.
            LRESULT r = CallWindowProcW(g_gameProc, hwnd, msg, wp, lp);
            auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
            RECT m = MonitorOf(hwnd);
            mm->ptMaxTrackSize.x = (std::max)(mm->ptMaxTrackSize.x, m.right - m.left);
            mm->ptMaxTrackSize.y = (std::max)(mm->ptMaxTrackSize.y, m.bottom - m.top);
            mm->ptMaxSize = mm->ptMaxTrackSize;
            return r;
        }
        break;
    case WM_ACTIVATEAPP:
        Log("display: game %s", wp ? "activated" : "deactivated");
        break;
    case WM_SB_FILL_MONITOR:
        if (g_fullscreen && !IsIconic(hwnd))
        {
            RECT m = MonitorOf(hwnd);
            SetWindowPos(hwnd, nullptr, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    case WM_SIZE:
        if (g_fullscreen && (wp == SIZE_RESTORED || wp == SIZE_MAXIMIZED))
        {
            // Restored from the taskbar or by the game itself: the size it comes back with is the
            // "normal" one Windows kept while it was minimised (the game's 800x600), so put the
            // window back over the whole monitor.
            RECT m = MonitorOf(hwnd);
            if (LOWORD(lp) != m.right - m.left || HIWORD(lp) != m.bottom - m.top)
            {
                Log("display: window came back at %ux%u, refilling the monitor", LOWORD(lp), HIWORD(lp));
                PostMessageW(hwnd, WM_SB_FILL_MONITOR, 0, 0);
            }
        }
        [[fallthrough]];
    case WM_PARENTNOTIFY: {
        LRESULT r = CallWindowProcW(g_gameProc, hwnd, msg, wp, lp);
        Layout();
        return r;
    }
    case WM_TIMER:
        if (wp == kTimer)
        {
            Layout();
            StallSamplerHeartbeat(GetCurrentThreadId());
            FrontendRunTest();
            if (g_captureMs && GetTickCount() - g_lastCapture >= g_captureMs)
            {
                g_lastCapture = GetTickCount();
                FrontendCapture();
            }
            return 0;
        }
        break;
    }
    return CallWindowProcW(g_gameProc, hwnd, msg, wp, lp);
}

void AdoptGameWindow(HWND hwnd)
{
    g_game = hwnd;
    FrontendSetWindow(hwnd);
    g_gameProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&GameProc)));
    SetTimer(hwnd, kTimer, 250, nullptr);
    {
        char dir[MAX_PATH];
        DWORD n = GetModuleFileNameA(nullptr, dir, MAX_PATH);
        while (n > 0 && dir[n - 1] != 92) n--;
        dir[n > 0 ? n - 1 : 0] = 0;
        InstallControlScaling(dir);
    }
    RECT client;
    GetClientRect(hwnd, &client);
    Log("display: game window %p, client %ldx%ld, %s", hwnd, client.right, client.bottom, g_fullscreen ? "borderless fullscreen" : "original window");
    if (g_fullscreen)
    {
        // Also the size Windows restores the window to after it was minimised.
        WINDOWPLACEMENT wp = {sizeof wp};
        if (GetWindowPlacement(hwnd, &wp))
        {
            wp.rcNormalPosition = MonitorOf(hwnd);
            wp.showCmd = (GetWindowLongW(hwnd, GWL_STYLE) & WS_VISIBLE) ? SW_SHOWNORMAL : SW_HIDE;
            SetWindowPlacement(hwnd, &wp);
        }
        if (client.right != MonitorOf(hwnd).right - MonitorOf(hwnd).left) PostMessageW(hwnd, WM_SB_FILL_MONITOR, 0, 0);
    }
}

// The game minimises and restores its own window around mode switches (0x61BE74), from the
// days of display mode changes. With one borderless window that only flickers, takes the
// window out of the foreground (DirectInput then stops reading keyboard and pads) and brings it
// back at its old 800x600. In fullscreen the game's own minimise calls are dropped; the player
// can still minimise (Alt+Tab, Win key) as usual.
BOOL WINAPI HookShowWindow(HWND hwnd, int cmd)
{
    if (g_fullscreen && hwnd && hwnd == g_game &&
        (cmd == SW_MINIMIZE || cmd == SW_SHOWMINIMIZED || cmd == SW_SHOWMINNOACTIVE || cmd == SW_FORCEMINIMIZE))
    {
        Log("display: game's own minimise (%d) skipped", cmd);
        return TRUE;
    }
    return g_showWindow(hwnd, cmd);
}

HWND WINAPI HookCreateWindowExA(DWORD exStyle, LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int w, int h,
                                HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    // The game's main window: top level, titled "NHL(R) 2004".
    bool isGame = !g_game && !parent && title && strncmp(title, "NHL", 3) == 0 && !(style & WS_CHILD);
    if (isGame && g_fullscreen)
    {
        RECT m = PrimaryMonitor();
        style = (style & (WS_VISIBLE | WS_DISABLED)) | kFullscreenStyle;
        exStyle &= ~(WS_EX_CLIENTEDGE | WS_EX_WINDOWEDGE | WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE);
        x = m.left;
        y = m.top;
        w = m.right - m.left;
        h = m.bottom - m.top;
    }
    HWND hwnd = g_createWindowExA(exStyle, cls, title, style, x, y, w, h, parent, menu, inst, param);
    if (isGame && hwnd) AdoptGameWindow(hwnd);
    return hwnd;
}
}  // namespace

// Windows' compatibility layer for old games reports the current display mode as 16 bit to
// nhl2004.exe (EnumDisplaySettingsA, ENUM_CURRENT_SETTINGS: 2560x1440, 16 bpp) while the desktop
// and every GDI bitmap stay 32 bit. Before a match the game photographs the menu with GDI for the
// loading screen and chose the picture's format from that 16: 32-bit pixels went into a 16-bit
// texture (colour noise, the picture twice side by side, the loading bar in the middle). The game
// now sees the depth its GDI bitmaps really have.
static decltype(&EnumDisplaySettingsA) g_enumDisplaySettingsA;

static BOOL WINAPI HookEnumDisplaySettingsA(LPCSTR device, DWORD mode, DEVMODEA* dm)
{
    BOOL r = g_enumDisplaySettingsA(device, mode, dm);
    if (!r || !dm || mode != ENUM_CURRENT_SETTINGS) return r;
    static DWORD real;
    if (!real)
    {
        HDC screen = GetDC(nullptr);
        HBITMAP probe = CreateCompatibleBitmap(screen, 1, 1);
        BITMAP b = {};
        if (probe && GetObjectA(probe, sizeof b, &b)) real = b.bmBitsPixel;
        if (probe) DeleteObject(probe);
        ReleaseDC(nullptr, screen);
    }
    if (real && dm->dmBitsPerPel != real)
    {
        static bool logged;
        if (!logged)
        {
            logged = true;
            Log("display: current mode reported with %lu bpp, GDI bitmaps have %lu: the game gets %lu", dm->dmBitsPerPel, real, real);
        }
        dm->dmBitsPerPel = real;
    }
    return r;
}

// The same loading screen: the game photographs the menu window with GDI (0x6A65C0: GetWindowRect,
// CreateCompatibleBitmap of that size, GetDIBits), copies the photo into a 1024x1024 texture and maps
// it with coordinates from the window size. That suits the original 800x600 window; at 1440p or 4K
// the window is larger than 1024 and the picture repeated 2x2 with a black band. The page in the
// photo is laid out for 800x600 in the window's top left corner (the zoom for the large window is
// not applied to it yet), so this one routine is told the window is 800x600: the original picture.
static decltype(&GetWindowRect) g_getWindowRect;

static BOOL WINAPI HookGetWindowRect(HWND wnd, LPRECT rect)
{
    BOOL r = g_getWindowRect(wnd, rect);
    auto from = reinterpret_cast<UINT_PTR>(_ReturnAddress());
    bool photo = r && rect && from >= 0x6A65C0 && from < 0x6A6700;
    static DWORD lastTeams;
    if (photo && GetTickCount() - lastTeams > 5000)  // once per loading screen (it photographs twice)
    {
        lastTeams = GetTickCount();
        FrontendReadMatchTeams();  // the loading page is still there
    }
    if (photo && (rect->right - rect->left > 800 || rect->bottom - rect->top > 600))
    {
        static int logged;
        if (logged++ < 2)
            Log("display: menu photo for the loading screen: window %ldx%ld, photographed as 800x600", rect->right - rect->left,
                rect->bottom - rect->top);
        rect->right = rect->left + 800;
        rect->bottom = rect->top + 600;
    }
    return r;
}

void InstallDisplay(HINSTANCE dll)
{
    char ini[MAX_PATH];
    DWORD n = GetModuleFileNameA(dll, ini, MAX_PATH);
    while (n > 0 && ini[n - 1] != '\\') n--;
    ini[n] = 0;
    strcat_s(ini, "steelblades.ini");
    g_fullscreen = GetPrivateProfileIntA("display", "fullscreen", 1, ini) != 0;
    g_vsync = GetPrivateProfileIntA("display", "vsync", 1, ini) != 0;
    g_gameWidth = GetPrivateProfileIntA("display", "width", 0, ini);
    g_gameHeight = GetPrivateProfileIntA("display", "height", 0, ini);
    g_widescreen = GetPrivateProfileIntA("display", "widescreen", 1, ini) != 0;
    if (!g_gameWidth || !g_gameHeight)
    {
        RECT m = PrimaryMonitor();
        g_gameHeight = m.bottom - m.top;
        g_gameWidth = g_gameHeight * 4 / 3;
        if (g_widescreen && m.right - m.left > static_cast<LONG>(g_gameWidth)) g_gameWidth = m.right - m.left;
    }
    g_labelScale = GetPrivateProfileIntA("display", "labelscale", 0, ini);
    g_fps = GetPrivateProfileIntA("display", "fps", 0, ini);
    if (g_fps)
    {
        QueryPerformanceFrequency(&g_paceFreq);
        g_paceTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!g_paceTimer) g_paceTimer = CreateWaitableTimerW(nullptr, TRUE, nullptr);
    }
    DEVMODEA dm = {};
    dm.dmSize = sizeof dm;
    EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &dm);
    Log("display: matches render at %ux%u (aspect %.3f%s), vsync %s, frame limit %u, monitor %lux%lu at %lu Hz", g_gameWidth,
        g_gameHeight, DisplayAspect(), DisplayAspect() > 1.34 ? ", Hor+" : "", g_vsync ? "on" : "off", g_fps, dm.dmPelsWidth, dm.dmPelsHeight, dm.dmDisplayFrequency);
    char value[16];
    if (GetEnvironmentVariableA("STEELBLADES_CAPTURE_FRONTEND", value, sizeof value))
        g_captureMs = (std::max<DWORD>)(1, strtoul(value, nullptr, 10)) * 1000;
    if (!PatchGameImport("USER32.dll", "CreateWindowExA", reinterpret_cast<void*>(&HookCreateWindowExA),
                         reinterpret_cast<void**>(&g_createWindowExA)))
        Log("display: CreateWindowExA import not found");
    if (!PatchGameImport("USER32.dll", "ShowWindow", reinterpret_cast<void*>(&HookShowWindow), reinterpret_cast<void**>(&g_showWindow)))
        Log("display: ShowWindow import not found");
    if (!PatchGameImport("USER32.dll", "EnumDisplaySettingsA", reinterpret_cast<void*>(&HookEnumDisplaySettingsA),
                         reinterpret_cast<void**>(&g_enumDisplaySettingsA)))
        Log("display: EnumDisplaySettingsA import not found");
    if (!PatchGameImport("USER32.dll", "GetWindowRect", reinterpret_cast<void*>(&HookGetWindowRect), reinterpret_cast<void**>(&g_getWindowRect)))
        Log("display: GetWindowRect import not found");
}

bool DisplayFullscreen() { return g_fullscreen; }
bool DisplayVsync() { return g_vsync; }

// Zoom of the HTML menu in percent (100 = its original 800x600 layout).
int FrontendZoom() { return g_zoom; }

// Size of the player name labels and their skill icons in the match. The game draws them at fixed pixel
// sizes (13 px text, 24 px icons) made for 640x480 to 1024x768; on a 1440p or 4K picture they become
// tiny. [display] labelscale: 0 = automatic (picture height / 768, at least 1), else percent.
double DisplayLabelScale(UINT height)
{
    if (g_labelScale > 0) return g_labelScale / 100.0;
    return height > 768 ? height / 768.0 : 1.0;
}

// Width / height of the match picture; above 4:3 the game's views are widened (Hor+).
double DisplayAspect() { return g_gameHeight ? static_cast<double>(g_gameWidth) / g_gameHeight : 4.0 / 3.0; }

// Frame limiter, called right before a frame is presented: waits until the frame's slot.
// Sleeps on a high-resolution timer until ~1 ms before, then spins for the exact moment.
// The schedule advances by whole periods, so a single late frame does not shift later ones;
// after a long stall (loading) it starts over instead of rushing to catch up.
void DisplayPaceFrame()
{
    if (!g_fps) return;
    const LONGLONG period = g_paceFreq.QuadPart / g_fps;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!g_paceNext.QuadPart || now.QuadPart - g_paceNext.QuadPart > period * 2)
    {
        g_paceNext.QuadPart = now.QuadPart + period;
        return;
    }
    LONGLONG wait = g_paceNext.QuadPart - now.QuadPart;
    LONGLONG coarse = wait - g_paceFreq.QuadPart / 1000;  // leave ~1 ms for spinning
    if (coarse > 0 && g_paceTimer)
    {
        LARGE_INTEGER due;
        due.QuadPart = -(coarse * 10000000 / g_paceFreq.QuadPart);  // relative, 100 ns units
        if (SetWaitableTimer(g_paceTimer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(g_paceTimer, INFINITE);
    }
    do
    {
        YieldProcessor();
        QueryPerformanceCounter(&now);
    } while (now.QuadPart < g_paceNext.QuadPart);
    g_paceNext.QuadPart += period;
}
void DisplayGameResolution(UINT* width, UINT* height)
{
    *width = g_gameWidth;
    *height = g_gameHeight;
}

// Destination of a presented frame: the back buffer scaled to fill the window's height or
// width, keeping its aspect ratio and centred.
bool DisplayPresentRect(HWND window, UINT bufferWidth, UINT bufferHeight, RECT* out)
{
    if (!g_fullscreen || !window || !bufferWidth || !bufferHeight) return false;
    RECT c;
    if (!GetClientRect(window, &c) || c.right <= 0 || c.bottom <= 0) return false;
    LONG w = c.right, h = static_cast<LONG>(static_cast<LONGLONG>(c.right) * bufferHeight / bufferWidth);
    if (h > c.bottom)
    {
        h = c.bottom;
        w = static_cast<LONG>(static_cast<LONGLONG>(c.bottom) * bufferWidth / bufferHeight);
    }
    out->left = (c.right - w) / 2;
    out->top = (c.bottom - h) / 2;
    out->right = out->left + w;
    out->bottom = out->top + h;
    return true;
}
