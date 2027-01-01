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
//   fullscreen=1     0 = a framed window on the desktop (same pipeline, client area of width x height,
//                    automatic: 75 % of the screen's height); the game's own window was a monitor-sized
//                    popup at its match resolution, so 'window' looked like fullscreen (player report 30.12.2026)
//   vsync=1          wait for the display refresh (no tearing)
//   widescreen=1     matches fill the whole monitor (Hor+: the original vertical view, more to
//                    the sides; HUD keeps its 4:3 proportions in the centre); 0 = original 4:3
//   width=0 height=0 render size of matches; 0 = the monitor's size (4:3 part of it without
//                    widescreen)
//   fps=0            frame limit (e.g. 60); 0 = none besides vsync. Paced with a high-resolution
//                    timer, so frames leave at even intervals also without vsync
#include "d3d8impl.h"
#include <vector>
#include <windowsx.h>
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
UINT g_targetW, g_targetH;  // size of the game's picture while its Direct3D device lives (DisplaySetGameTarget)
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

constexpr LONG kFullscreenStyle = WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
constexpr LONG kWindowStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
constexpr DWORD kDroppedExStyle = WS_EX_CLIENTEDGE | WS_EX_WINDOWEDGE | WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE | WS_EX_TOPMOST;
LONG g_windowW, g_windowH;  // client size in window mode
POINT g_windowPos = {LONG_MIN, LONG_MIN};  // window mode: where the window stays (moved only by the player)
bool g_playerMoving;

// The rectangle the game window must have: the monitor, or in window mode a framed window around a client
// area of g_windowW x g_windowH (centred on the work area at first, later where the player dragged it).
RECT WantedWindowRect(HWND hwnd)
{
    if (g_fullscreen) return MonitorOf(hwnd);
    RECT r = {0, 0, g_windowW, g_windowH};
    AdjustWindowRectEx(&r, kWindowStyle, FALSE, 0);
    LONG w = r.right - r.left, h = r.bottom - r.top;
    if (g_windowPos.x == LONG_MIN)
    {
        MONITORINFO mi = {sizeof mi};
        GetMonitorInfoW(hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY) : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
        const RECT& wa = mi.rcWork;
        g_windowPos = {wa.left + (std::max)(0L, (wa.right - wa.left - w) / 2), wa.top + (std::max)(0L, (wa.bottom - wa.top - h) / 2)};
    }
    return {g_windowPos.x, g_windowPos.y, g_windowPos.x + w, g_windowPos.y + h};
}

// The client size the game window must have (the swap chain's size).
SIZE WantedClient(HWND hwnd)
{
    if (!g_fullscreen) return {g_windowW, g_windowH};
    RECT m = MonitorOf(hwnd);
    return {m.right - m.left, m.bottom - m.top};
}

void ComputeContent(int cw, int ch)
{
    // Test (STEELBLADES_TEST_ZOOMSCREEN=<width>x<height>): the menu zoom of a screen larger than this
    // PC's (3840x2160 -> 360 %); the menu is then cut off at the window's edges.
    static int testW = -1, testH = 0;
    if (testW < 0)
    {
        char v[32] = {};
        testW = 0;
        if (GetEnvironmentVariableA("STEELBLADES_TEST_ZOOMSCREEN", v, sizeof v) && sscanf_s(v, "%dx%d", &testW, &testH) != 2) testW = 0;
    }
    if (testW > 0 && testH > 0)
    {
        cw = testW;
        ch = testH;
    }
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
    if (msg == WM_WINDOWPOSCHANGING)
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

void UpdateBars(bool place);

void Layout()
{
    if (!g_game) return;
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
    UpdateBars(true);
}

// In a match the game takes the client coordinates of its mouse messages (handlers at 0x6544b0 and
// 0x654510 -> 0x653fd0) and of GetCursorPos + ScreenToClient (0x659938) as points of its display mode,
// the match resolution. The window has the monitor's size, so with supersampling (5120x2880 in a
// 2560x1440 window) or a match resolution other than the monitor's, a click in the pause menu or the
// replay controls hit another place than the pointer showed (user test 29.12.2026). While the game's
// Direct3D device lives (its picture size from device8.cpp), client points are mapped into the picture
// as it is shown (DisplayPresentRect). In the menus (no device) nothing changes.
bool MatchPointFromClient(POINT* p)
{
    if (!g_game || !g_targetW || !g_targetH) return false;
    RECT c, r;
    if (!GetClientRect(g_game, &c) ||
        (static_cast<UINT>(c.right) == g_targetW && static_cast<UINT>(c.bottom) == g_targetH && DisplayAspect() <= 1.34) ||
        !DisplayPresentRect(c.right, c.bottom, g_targetW, g_targetH, &r) || r.right <= r.left || r.bottom <= r.top)
        return false;
    LONG x = static_cast<LONG>(static_cast<LONGLONG>(p->x - r.left) * static_cast<LONG>(g_targetW) / (r.right - r.left));
    LONG y = static_cast<LONG>(static_cast<LONGLONG>(p->y - r.top) * static_cast<LONG>(g_targetH) / (r.bottom - r.top));
    // On a wide picture device8.cpp draws the pause menu and the replay controls in the centred 4:3 area
    // (ApplyHudProjection), the game hit-tests them over the whole width: x is spread out from the centre
    // by the same factor (user test 29.12.2026: in the replay the button left of the pointer lit up).
    double aspect = DisplayAspect();
    if (aspect > 1.34)
    {
        double cx = g_targetW / 2.0, spread = cx + (x - cx) * aspect / (4.0 / 3.0);
        x = static_cast<LONG>((std::max)(0.0, (std::min)(static_cast<double>(g_targetW - 1), spread)));
    }
    static int logged;
    if (logged++ < 3)
        Log("display: match pointer %ld,%ld of the %ldx%ld window -> %ld,%ld of %ux%u", p->x, p->y, c.right, c.bottom, x, y, g_targetW, g_targetH);
    p->x = x;
    p->y = y;
    return true;
}

// Test (STEELBLADES_TEST_MATCHMOUSE=1): 40 s after the match picture appeared, mouse moves to three
// client points go to the game window; the log shows the game's own pointer after each (0x7d5aec,
// 0x7d5488, set by its mouse handlers through 0x653fd0).
void MatchMouseTest(HWND hwnd)
{
    static int state = -1;
    static DWORD since;
    if (state == -1)
    {
        char v[8] = {};
        state = GetEnvironmentVariableA("STEELBLADES_TEST_MATCHMOUSE", v, sizeof v) && v[0] == '1' ? 0 : 2;
    }
    if (state != 0) return;
    if (!g_targetW || g_targetW < 1000)
    {
        since = 0;
        return;
    }
    if (!since) since = GetTickCount();
    if (GetTickCount() - since < 40000) return;
    state = 1;
    RECT c;
    GetClientRect(hwnd, &c);
    const POINT points[] = {{100, 100}, {c.right / 2, c.bottom / 2}, {c.right - 1, c.bottom - 1}};
    for (const POINT& p : points)
    {
        SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(p.x, p.y));
        Log("test: match mouse %ld,%ld of %ldx%ld -> game pointer %ld,%ld", p.x, p.y, c.right, c.bottom,
            *reinterpret_cast<volatile LONG*>(0x7d5aec), *reinterpret_cast<volatile LONG*>(0x7d5488));
    }
}

// Black covers over the bars beside the 4:3 menu. A flip-model swap chain's last frame stays on the window
// after the device is gone and GDI paints under it; the black frame device8.cpp presents before the release
// also goes through overlays that draw into every Present (user test 29.12.2026: NVIDIA's "Screenshot
// gespeichert" stayed in the right bar of the main menu). Child windows lie above that frame. Shown while
// the game has no Direct3D device (menus), hidden while it renders (loading screen, match).
HWND g_bars[4];

LRESULT CALLBACK BarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;  // clicks go to the game window as before
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void UpdateBars(bool place)
{
    if (!g_game) return;
    static bool creating;
    if (creating) return;  // WM_PARENTNOTIFY of a new child -> Layout -> here again
    if (!g_bars[0])
    {
        creating = true;
        WNDCLASSW wc = {};
        wc.lpfnWndProc = BarProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        wc.lpszClassName = L"SteelBladesBar";
        RegisterClassW(&wc);
        HWND made[4] = {};
        for (HWND& b : made)
            b = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_NOPARENTNOTIFY, L"SteelBladesBar", L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, g_game, nullptr,
                                wc.hInstance, nullptr);
        bool all = made[0] && made[1] && made[2] && made[3];
        if (all)
            for (int i = 0; i < 4; i++) g_bars[i] = made[i];
        else
            for (HWND m : made)
                if (m) DestroyWindow(m);
        creating = false;
        Log("display: menu bar covers %s (error %lu)", all ? "made" : "not made", all ? 0ul : GetLastError());
        place = true;
    }
    if (!g_bars[0]) return;
    bool show = !g_targetW;
    static int shown = -1, logged;
    if (show != (shown == 1) && logged++ < 10) Log("display: menu bar covers %s", show ? "shown" : "hidden");
    shown = show ? 1 : 0;
    bool own =GetWindowThreadProcessId(g_game, nullptr) == GetCurrentThreadId();
    RECT c;
    GetClientRect(g_game, &c);
    const RECT parts[4] = {{0, 0, g_content.left, c.bottom},
                           {g_content.right, 0, c.right, c.bottom},
                           {g_content.left, 0, g_content.right, g_content.top},
                           {g_content.left, g_content.bottom, g_content.right, c.bottom}};
    for (int i = 0; i < 4; i++)
    {
        bool on = show && parts[i].right > parts[i].left && parts[i].bottom > parts[i].top;
        if (!own)
        {
            ShowWindowAsync(g_bars[i], on ? SW_SHOWNOACTIVATE : SW_HIDE);
            continue;
        }
        if (on && place)
            SetWindowPos(g_bars[i], HWND_BOTTOM, parts[i].left, parts[i].top, parts[i].right - parts[i].left, parts[i].bottom - parts[i].top,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else if (on != (IsWindowVisible(g_bars[i]) != FALSE))
            SetWindowPos(g_bars[i], HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | (on ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    }
}

LRESULT CALLBACK GameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ENTERSIZEMOVE:
        g_playerMoving = true;
        break;
    case WM_EXITSIZEMOVE:
        g_playerMoving = false;
        if (!g_fullscreen)
        {
            RECT w;
            if (GetWindowRect(hwnd, &w)) g_windowPos = {w.left, w.top};
        }
        break;
    case WM_WINDOWPOSCHANGING:
        if (!g_fullscreen)
        {
            // Window mode: the game's own size and position changes (to its 800x600 menu window and to its
            // match resolution at 0,0) are replaced by the window's; the player can still drag it.
            LRESULT r = CallWindowProcW(g_gameProc, hwnd, msg, wp, lp);
            auto* pos = reinterpret_cast<WINDOWPOS*>(lp);
            if (!IsIconic(hwnd))
            {
                RECT want = WantedWindowRect(hwnd);
                pos->cx = want.right - want.left;
                pos->cy = want.bottom - want.top;
                pos->flags &= ~SWP_NOSIZE;
                if (!g_playerMoving)
                {
                    pos->x = want.left;
                    pos->y = want.top;
                    pos->flags &= ~SWP_NOMOVE;
                }
            }
            return r;
        }
        {
            // The game's own handler runs first and may ask for its 800x600 window (player report
            // 28.12.2026: a small centred window with 200 % supersampling); the monitor size is set after it.
            LRESULT r = CallWindowProcW(g_gameProc, hwnd, msg, wp, lp);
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
            return r;
        }
        break;
    case WM_STYLECHANGING:
        if (wp == static_cast<WPARAM>(GWL_STYLE))
        {
            auto* st = reinterpret_cast<STYLESTRUCT*>(lp);
            st->styleNew = (st->styleNew & (WS_VISIBLE | WS_MINIMIZE | WS_DISABLED)) | (g_fullscreen ? kFullscreenStyle : kWindowStyle);
        }
        else if (wp == static_cast<WPARAM>(GWL_EXSTYLE))
        {
            auto* st = reinterpret_cast<STYLESTRUCT*>(lp);
            st->styleNew &= ~kDroppedExStyle;
        }
        break;
    case WM_ERASEBKGND:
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
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
    case WM_XBUTTONDBLCLK: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (MatchPointFromClient(&p)) lp = MAKELPARAM(static_cast<WORD>(p.x), static_cast<WORD>(p.y));
        break;
    }
    case WM_ACTIVATEAPP:
        Log("display: game %s", wp ? "activated" : "deactivated");
        break;
    case WM_SB_FILL_MONITOR:
        if (!IsIconic(hwnd))
        {
            RECT m = WantedWindowRect(hwnd), before = {}, after = {};
            GetWindowRect(hwnd, &before);
            SetWindowPos(hwnd, nullptr, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_NOZORDER | SWP_NOACTIVATE);
            GetWindowRect(hwnd, &after);
            static int logged;
            if (logged++ < 8)
                Log("display: window %ldx%ld at %ld,%ld put to its place -> %ldx%ld at %ld,%ld", before.right - before.left,
                    before.bottom - before.top, before.left, before.top, after.right - after.left, after.bottom - after.top, after.left, after.top);
        }
        return 0;
    case WM_SIZE:
        if (wp == SIZE_RESTORED || wp == SIZE_MAXIMIZED)
        {
            // Restored from the taskbar or by the game itself: the size it comes back with is the
            // "normal" one Windows kept while it was minimised (the game's 800x600), so put the
            // window back over the whole monitor.
            SIZE want = WantedClient(hwnd);
            if (LOWORD(lp) != want.cx || HIWORD(lp) != want.cy)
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
            MatchMouseTest(hwnd);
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
    Log("display: game window %p, client %ldx%ld, %s", hwnd, client.right, client.bottom, g_fullscreen ? "borderless fullscreen" : "framed window");
    {
        // Also the size Windows restores the window to after it was minimised.
        WINDOWPLACEMENT wp = {sizeof wp};
        if (GetWindowPlacement(hwnd, &wp))
        {
            wp.rcNormalPosition = WantedWindowRect(hwnd);
            wp.showCmd = (GetWindowLongW(hwnd, GWL_STYLE) & WS_VISIBLE) ? SW_SHOWNORMAL : SW_HIDE;
            SetWindowPlacement(hwnd, &wp);
        }
        SIZE want = WantedClient(hwnd);
        if (client.right != want.cx || client.bottom != want.cy) PostMessageW(hwnd, WM_SB_FILL_MONITOR, 0, 0);
    }
}

// The game minimises and restores its own window around mode switches (0x61BE74), from the
// days of display mode changes. With one borderless window that only flickers, takes the
// window out of the foreground (DirectInput then stops reading keyboard and pads) and brings it
// back at its old 800x600. In fullscreen the game's own minimise calls are dropped; the player
// can still minimise (Alt+Tab, Win key) as usual.
BOOL WINAPI HookShowWindow(HWND hwnd, int cmd)
{
    if (hwnd && hwnd == g_game &&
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
    if (isGame)
    {
        RECT m = WantedWindowRect(nullptr);
        style = (style & (WS_VISIBLE | WS_DISABLED)) | (g_fullscreen ? kFullscreenStyle : kWindowStyle);
        exStyle &= ~kDroppedExStyle;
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

// The game switches the display mode to its match resolution (and back). In borderless fullscreen no
// switch is needed: the picture is scaled into the monitor-sized window. With supersampling the asked-for
// mode (e.g. 5120x2880) does not exist; the game then fell back to 800x600 and the whole desktop ran at
// 800x600 (player report 28.12.2026: "Bild immer noch zu klein", a screenshot of 800x600). Mode switches
// are reported as done and not carried out.
static decltype(&ChangeDisplaySettingsA) g_changeDisplaySettings;
static decltype(&ChangeDisplaySettingsExA) g_changeDisplaySettingsEx;

static LONG SkippedModeSwitch(const DEVMODEA* dm, DWORD flags)
{
    static int logged;
    if (logged++ < 12)
        Log("display: game's display mode switch to %lux%lu %lu bpp (flags %lx) skipped", dm ? dm->dmPelsWidth : 0,
            dm ? dm->dmPelsHeight : 0, dm ? dm->dmBitsPerPel : 0, flags);
    // A real switch repaints every window. The game relies on that when it leaves a match: it releases the
    // device and draws the 4:3 menu with GDI, so without a repaint the bars beside it keep the last match
    // frame (player report 28.12.2026). WM_ERASEBKGND paints the window black, the menu redraws itself.
    if (g_game && IsWindow(g_game))
        RedrawWindow(g_game, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    return DISP_CHANGE_SUCCESSFUL;
}

static LONG WINAPI HookChangeDisplaySettingsA(DEVMODEA* dm, DWORD flags)
{
    return SkippedModeSwitch(dm, flags);
}

static LONG WINAPI HookChangeDisplaySettingsExA(LPCSTR, DEVMODEA* dm, HWND, DWORD flags, LPVOID)
{
    return SkippedModeSwitch(dm, flags);
}

static decltype(&ScreenToClient) g_screenToClient;

static BOOL WINAPI HookScreenToClient(HWND wnd, LPPOINT p)
{
    BOOL ok = g_screenToClient(wnd, p);
    if (ok && p && wnd == g_game) MatchPointFromClient(p);
    return ok;
}

// The game keeps the mouse inside the rectangle of the display mode it believes it switched to (0x653fd0:
// limits from 0x6541e0, 800x600 in the menus) and puts the cursor back with SetCursorPos whenever a mouse
// message lies outside. With the mode switch skipped the menu is 1920x1440 or larger: the pointer jumped
// back to the left at x 800 and never reached the X at the top right (player report 28.12.2026). Windows
// already keeps it on the borderless window, which covers the monitor.
static BOOL WINAPI HookSetCursorPos(int x, int y)
{
    static int logged;
    if (logged++ < 3) Log("display: game's cursor confinement to %d,%d skipped ", x, y);
    return TRUE;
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
    if (!g_fullscreen)
    {
        // Window mode: the window's client area is the render size. Automatic: 75 % of the work area's height;
        // a chosen size that does not fit on the screen with its frame shrinks, keeping its shape.
        MONITORINFO mi = {sizeof mi};
        GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
        RECT frame = {0, 0, 0, 0};
        AdjustWindowRectEx(&frame, kWindowStyle, FALSE, 0);
        LONG maxW = (mi.rcWork.right - mi.rcWork.left) - (frame.right - frame.left);
        LONG maxH = (mi.rcWork.bottom - mi.rcWork.top) - (frame.bottom - frame.top);
        double aspect = g_gameWidth && g_gameHeight ? static_cast<double>(g_gameWidth) / g_gameHeight
                        : g_widescreen ? static_cast<double>(mi.rcMonitor.right - mi.rcMonitor.left) / (mi.rcMonitor.bottom - mi.rcMonitor.top)
                                       : 4.0 / 3.0;
        LONG h = g_gameWidth && g_gameHeight ? static_cast<LONG>(g_gameHeight) : (mi.rcWork.bottom - mi.rcWork.top) * 3 / 4;
        LONG w = static_cast<LONG>(h * aspect + 0.5);
        if (w > maxW) w = maxW, h = static_cast<LONG>(w / aspect);
        if (h > maxH) h = maxH, w = static_cast<LONG>(h * aspect);
        g_windowW = (std::max)(640L, w) & ~1L;
        g_windowH = (std::max)(480L, h) & ~1L;
        g_gameWidth = g_windowW;
        g_gameHeight = g_windowH;
        if (!g_widescreen) g_gameWidth = (std::min)(g_gameWidth, g_gameHeight * 4 / 3);
        Log("display: window mode, client %ldx%ld", g_windowW, g_windowH);
    }
    if (!g_gameWidth || !g_gameHeight)
    {
        RECT m = PrimaryMonitor();
        g_gameHeight = m.bottom - m.top;
        g_gameWidth = g_gameHeight * 4 / 3;
        if (g_widescreen && m.right - m.left > static_cast<LONG>(g_gameWidth)) g_gameWidth = m.right - m.left;
    }
    // [display] supersample = internal resolution in percent of each side (fullscreen only): the match
    // is rendered larger and gfx.cpp filters it down to the screen
    int ss = GetPrivateProfileIntA("display", "supersample", 100, ini);
    char ssEnv[16];
    if (GetEnvironmentVariableA("STEELBLADES_SUPERSAMPLE", ssEnv, sizeof ssEnv)) ss = atoi(ssEnv);
    ss = (std::min)((std::max)(ss, 100), 200);
    if (ss > 100 && g_fullscreen)
    {
        UINT w = g_gameWidth * ss / 100, h = g_gameHeight * ss / 100;
        if (w > 8192 || h > 8192) w = g_gameWidth * 8192 / (std::max)(g_gameWidth, g_gameHeight), h = g_gameHeight * 8192 / (std::max)(g_gameWidth, g_gameHeight);
        Log("display: supersampling %d%%: %ux%u -> %ux%u", ss, g_gameWidth, g_gameHeight, w & ~1u, h & ~1u);
        g_gameWidth = w & ~1u;
        g_gameHeight = h & ~1u;
    }
    g_labelScale = GetPrivateProfileIntA("display", "labelscale", 0, ini);
    g_fps = GetPrivateProfileIntA("display", "fps", 0, ini);
    GfxInstall(ini);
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
    if (!PatchGameImport("USER32.dll", "ChangeDisplaySettingsA", reinterpret_cast<void*>(&HookChangeDisplaySettingsA),
                         reinterpret_cast<void**>(&g_changeDisplaySettings)))
        Log("display: ChangeDisplaySettingsA import not found");
    PatchGameImport("USER32.dll", "ChangeDisplaySettingsExA", reinterpret_cast<void*>(&HookChangeDisplaySettingsExA),
                    reinterpret_cast<void**>(&g_changeDisplaySettingsEx));  // imported only by some builds
    if (!PatchGameImport("USER32.dll", "GetWindowRect", reinterpret_cast<void*>(&HookGetWindowRect), reinterpret_cast<void**>(&g_getWindowRect)))
        Log("display: GetWindowRect import not found");
    void* original = nullptr;
    if (!PatchGameImport("USER32.dll", "SetCursorPos", reinterpret_cast<void*>(&HookSetCursorPos), &original))
        Log("display: SetCursorPos import not found");
    if (!PatchGameImport("USER32.dll", "ScreenToClient", reinterpret_cast<void*>(&HookScreenToClient), reinterpret_cast<void**>(&g_screenToClient)))
        Log("display: ScreenToClient import not found");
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
void DisplaySetGameTarget(UINT width, UINT height)
{
    g_targetW = width;
    g_targetH = height;
    UpdateBars(false);
}
void DisplayGameResolution(UINT* width, UINT* height)
{
    *width = g_gameWidth;
    *height = g_gameHeight;
}

// Destination of a presented frame in the swap chain (targetWidth x targetHeight): the game's picture
// scaled to fill its height or width, keeping its aspect ratio and centred.
bool DisplayPresentRect(UINT targetWidth, UINT targetHeight, UINT bufferWidth, UINT bufferHeight, RECT* out)
{
    if (!targetWidth || !targetHeight || !bufferWidth || !bufferHeight) return false;
    LONG cw = static_cast<LONG>(targetWidth), ch = static_cast<LONG>(targetHeight);
    LONG w = cw, h = static_cast<LONG>(static_cast<LONGLONG>(cw) * bufferHeight / bufferWidth);
    if (h > ch)
    {
        h = ch;
        w = static_cast<LONG>(static_cast<LONGLONG>(ch) * bufferWidth / bufferHeight);
    }
    out->left = (cw - w) / 2;
    out->top = (ch - h) / 2;
    out->right = out->left + w;
    out->bottom = out->top + h;
    return true;
}

// Size of the swap chain for the game's window: always the monitor's (the window covers it), whatever
// size the window has at that moment. false: another window (the game's small probe window at start).
bool DisplaySwapChainSize(HWND window, UINT* width, UINT* height)
{
    if (!window || window != g_game) return false;
    SIZE want = WantedClient(window);
    *width = static_cast<UINT>(want.cx);
    *height = static_cast<UINT>(want.cy);
    return *width > 0 && *height > 0;
}

// Called before each presented frame: a game window that does not cover its monitor (anything that
// shrank it) is put back over the monitor on its own thread.
void DisplayKeepFilled(HWND window)
{
    if (!window || window != g_game || IsIconic(window)) return;
    static DWORD last;
    if (GetTickCount() - last < 500) return;
    RECT c;
    SIZE want = WantedClient(window);
    if (!GetClientRect(window, &c) || (c.right == want.cx && c.bottom == want.cy)) return;
    last = GetTickCount();
    PostMessageW(window, WM_SB_FILL_MONITOR, 0, 0);
}
