// Gamepads: XInput controllers (Xbox pads, and everything that presents itself as one: Steam
// Input, DS4Windows, 8BitDo in X mode, ...) and PlayStation pads (DualShock 4, DualSense, read
// through DirectInput and mapped to the Xbox layout) are offered to the game as their own DirectInput
// joysticks, one per connected pad, instead of the device Windows' DirectInput driver makes of
// them. The Windows driver puts both triggers on one axis (pressing both reads as neither) and
// cannot report them as buttons, so the game's eleven actions did not fit on the pad.
//
// Layout of the bridged pad: axes X/Y left stick, Z/Rz right stick (the game reads its second
// stick from Z/Rz, like the pads of 2003); POV = d-pad (the game reads it as a separate 4-way
// direction, the pause menu does not use it). The button
// numbers are chosen so that the game's own default joystick assignment (made for the pads of
// 2003: actions -> buttons 1,4,2,5,9,3,8,7,6,12) gives a console layout on an Xbox pad:
//   1 A pass/switch      2 X shoot             3 LT hook/tie-up     4 Y saucer/poke check
//   5 B deke/body check  6 Back line change    7 LB shift           8 RT speed burst
//   9 Start pause        10 LS                 11 RS                12 RB shoot on deke/charge hit
// "Activate fight" has no default on any joystick; the player assigns it in the settings.
// Button names as the game shows them in its controller settings: "A", "LT", ...
//
// The pad reads neutral while another program is in front: XInput, unlike DirectInput in
// foreground mode, would otherwise steer the game while the player uses the pad elsewhere.
//
// steelblades.ini [input] xinput=0 turns the bridge off (Windows' own device again).
// Tests: STEELBLADES_TESTPAD=1 offers one pad driven only by the tour step "pad" (TestPadSet),
// never by a real controller, and ignores the foreground rule.
#define DIRECTINPUT_VERSION 0x0700
#define NOMINMAX
#include "d3d8impl.h"
#include <dinput.h>
#include <xinput.h>
#include <cmath>
#include <set>
#include <memory>
#include <atomic>
#include <algorithm>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <string>

namespace {
using CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, LPDIRECTINPUTA*, LPUNKNOWN);
using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirectInputA*, REFGUID, LPDIRECTINPUTDEVICEA*, LPUNKNOWN);
using EnumDevicesFn = HRESULT(STDMETHODCALLTYPE*)(IDirectInputA*, DWORD, LPDIENUMDEVICESCALLBACKA, LPVOID, DWORD);
using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

CreateFn g_create;
CreateDeviceFn g_createDevice;
EnumDevicesFn g_enumDevices;
GetStateFn g_xinputGetState;
bool g_testPad;
bool g_slotsPatched;

// Test pad state, set from the tour runner (UI thread), read by the game's input thread.
std::mutex g_testMutex;
XINPUT_GAMEPAD g_testState;
DWORD g_testUntil;  // 0 = hold
// Timed test script (tour step "padscript <file>"): lines "<seconds> <pad spec>", seconds from
// the step on. It runs on the game's input reads, so it goes on while a match hides the menu.
std::vector<std::pair<DWORD, std::string>> g_script;
size_t g_scriptNext;
DWORD g_scriptStart;

// While a menu page is up the left stick steers the mouse pointer (MenuPointerThread). The game reads
// the pad too and turns stick moves into its own menu events (game setup: move the controller icon to a
// team), so one stick did both. In menus the game gets the D-pad as its stick instead, and the stick
// only moves the pointer.
std::atomic<bool> g_menuPointer{false};

constexpr int kMaxPads = 4;
constexpr int kAxes = 4, kButtons = 12, kPovs = 1;
constexpr const char* kButtonNames[kButtons] = {"A", "X", "LT", "Y", "B", "Back", "LB", "RT", "Start", "LS", "RS", "RB"};
constexpr WORD kLeftTrigger = 0x0400, kRightTrigger = 0x0800;  // unused bits of wButtons stand for the triggers
constexpr WORD kButtonSources[kButtons] = {XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_X, kLeftTrigger, XINPUT_GAMEPAD_Y,
                                           XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_LEFT_SHOULDER, kRightTrigger,
                                           XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
                                           XINPUT_GAMEPAD_RIGHT_SHOULDER};
constexpr BYTE kTriggerThreshold = 30;

// {5B1E7A40-1D6C-4F7B-9A3E-53544545C000}: last byte = pad number
GUID PadInstanceGuid(int pad)
{
    GUID g = {0x5b1e7a40, 0x1d6c, 0x4f7b, {0x9a, 0x3e, 0x53, 0x54, 0x45, 0x45, 0xc0, 0x00}};
    g.Data4[7] = static_cast<BYTE>(pad);
    return g;
}

int PadFromGuid(REFGUID guid)
{
    for (int i = 0; i < kMaxPads; i++)
        if (IsEqualGUID(guid, PadInstanceGuid(i))) return i;
    return -1;
}

// "PIDVID" product GUID of the Windows driver's Xbox 360 pad, as games expect from a HID joystick.
const GUID kProductGuid = {0x028e045e, 0x0000, 0x0000, {0x00, 0x00, 0x50, 0x49, 0x44, 0x56, 0x49, 0x44}};

// PlayStation pads without a driver like DS4Windows: the bridge reads their HID input reports
// itself (the layout is fixed by the pad, not by a driver) and gives the game the Xbox layout.
// Through DirectInput the axes depend on Windows' mapping: on a DualShock 4 (2nd generation,
// USB) Z and Rz, taken as the right stick, rested at the extremes, which held the right stick
// at full deflection all the time (constant checks, the menu kept scrolling, the pad jumped
// between the teams). The pad's own DirectInput device stays hidden from the game.
//
// Reports (byte 0 = report id):
//   DualShock 4 USB, and Bluetooth short report 0x01: base 1; Bluetooth full report 0x11: base 3
//     [b] LX [b+1] LY [b+2] RX [b+3] RY (0..255, 128 centre, y down)
//     [b+4] d-pad hat (low nibble, 0 up clockwise, 8 none), 0x10 square 0x20 cross 0x40 circle 0x80 triangle
//     [b+5] 0x01 L1 0x02 R1 0x04 L2 0x08 R2 0x10 share 0x20 options 0x40 L3 0x80 R3
//     [b+6] 0x01 PS 0x02 touchpad    [b+7] L2 analogue  [b+8] R2 analogue
//   DualSense USB 0x01 (64 bytes): base 1; Bluetooth 0x31: base 2
//     [b] LX [b+1] LY [b+2] RX [b+3] RY [b+4] L2 [b+5] R2 [b+7..b+9] buttons as above
//   DualSense Bluetooth short report 0x01 (10 bytes): DualShock 4 layout.
bool IsSonyPad(DWORD productData1)
{
    if (LOWORD(productData1) != 0x054c) return false;
    switch (HIWORD(productData1))
    {
    case 0x05c4:  // DualShock 4
    case 0x09cc:  // DualShock 4 (2nd generation)
    case 0x0ba0:  // DualShock 4 USB wireless adapter
    case 0x0ce6:  // DualSense
    case 0x0df2:  // DualSense Edge
        return true;
    default:
        return false;
    }
}

struct SonyPad
{
    std::wstring path;
    WORD pid = 0;
    HANDLE file = INVALID_HANDLE_VALUE;
    HANDLE stop = nullptr;
    HANDLE thread = nullptr;
    std::atomic<bool> dead{false};
    std::mutex m;
    std::vector<BYTE> report;  // latest input report
    DWORD length = 0;
    bool logged = false;
    DWORD lastButtons = 0;
};

std::mutex g_sonyMutex;
std::vector<std::shared_ptr<SonyPad>> g_sony;  // attached PlayStation pads, in the order found
HANDLE g_sonyScanThread;

DWORD WINAPI SonyReader(LPVOID param)
{
    auto* p = static_cast<SonyPad*>(param);
    std::vector<BYTE> buf(std::max<size_t>(p->report.size(), 64));
    OVERLAPPED ov = {};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE waits[2] = {ov.hEvent, p->stop};
    for (;;)
    {
        ResetEvent(ov.hEvent);
        DWORD got = 0;
        if (!ReadFile(p->file, buf.data(), static_cast<DWORD>(buf.size()), nullptr, &ov) && GetLastError() != ERROR_IO_PENDING) break;
        DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (w != WAIT_OBJECT_0)
        {
            CancelIo(p->file);
            GetOverlappedResult(p->file, &ov, &got, TRUE);
            break;
        }
        if (!GetOverlappedResult(p->file, &ov, &got, FALSE)) break;
        std::lock_guard<std::mutex> lock(p->m);
        memcpy(p->report.data(), buf.data(), std::min<size_t>(got, p->report.size()));
        p->length = got;
    }
    CloseHandle(ov.hEvent);
    p->dead = true;
    return 0;
}

std::shared_ptr<SonyPad> OpenSony(const wchar_t* path)
{
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (f == INVALID_HANDLE_VALUE) return nullptr;
    HIDD_ATTRIBUTES a = {sizeof a};
    PHIDP_PREPARSED_DATA pre = nullptr;
    HIDP_CAPS caps = {};
    bool ok = HidD_GetAttributes(f, &a) && IsSonyPad(MAKELONG(a.VendorID, a.ProductID)) && HidD_GetPreparsedData(f, &pre) &&
              HidP_GetCaps(pre, &caps) == HIDP_STATUS_SUCCESS && caps.UsagePage == 1 && (caps.Usage == 4 || caps.Usage == 5);
    if (pre) HidD_FreePreparsedData(pre);
    if (!ok)
    {
        CloseHandle(f);
        return nullptr;
    }
    auto p = std::make_shared<SonyPad>();
    p->path = path;
    p->pid = a.ProductID;
    p->file = f;
    p->report.assign(std::max<USHORT>(caps.InputReportByteLength, 64), 0);
    p->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    p->thread = CreateThread(nullptr, 0, SonyReader, p.get(), 0, nullptr);
    Log("input: PlayStation pad %04x:%04x found (HID, reports of %u bytes), bridged with the Xbox layout", a.VendorID, a.ProductID,
        caps.InputReportByteLength);
    return p;
}

void CloseSony(const std::shared_ptr<SonyPad>& p)
{
    SetEvent(p->stop);
    WaitForSingleObject(p->thread, 2000);
    CloseHandle(p->thread);
    CloseHandle(p->stop);
    CloseHandle(p->file);
}

// Finds PlayStation pads that were connected or removed (also pads switched on later).
void ScanSony()
{
    GUID hid;
    HidD_GetHidGuid(&hid);
    HDEVINFO set = SetupDiGetClassDevsW(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> paths;
    SP_DEVICE_INTERFACE_DATA iface = {sizeof iface};
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hid, i, &iface); i++)
    {
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &iface, nullptr, 0, &size, nullptr);
        if (!size) continue;
        std::vector<BYTE> detail(size);
        auto* d = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detail.data());
        d->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &iface, d, size, nullptr, nullptr)) continue;
        std::wstring path = d->DevicePath;
        std::wstring lower = path;
        for (auto& c : lower) c = static_cast<wchar_t>(towlower(c));
        if (lower.find(L"vid_054c") != std::wstring::npos) paths.push_back(path);
    }
    SetupDiDestroyDeviceInfoList(set);

    std::vector<std::shared_ptr<SonyPad>> keep, gone;
    {
        std::lock_guard<std::mutex> lock(g_sonyMutex);
        for (auto& p : g_sony)
            (!p->dead && std::find(paths.begin(), paths.end(), p->path) != paths.end() ? keep : gone).push_back(p);
    }
    std::vector<std::shared_ptr<SonyPad>> added;
    for (auto& path : paths)
    {
        bool known = false;
        for (auto& p : keep) known |= p->path == path;
        if (!known)
            if (auto p = OpenSony(path.c_str())) added.push_back(p);
    }
    if (gone.empty() && added.empty()) return;
    {
        std::lock_guard<std::mutex> lock(g_sonyMutex);
        g_sony = keep;  // the pads still there keep their order, new ones come last
        g_sony.insert(g_sony.end(), added.begin(), added.end());
    }
    for (auto& p : gone)
    {
        Log("input: PlayStation pad removed");
        CloseSony(p);
    }
}

DWORD WINAPI SonyScanThread(LPVOID)
{
    for (;;)
    {
        Sleep(2000);
        ScanSony();
    }
}

void StartSonyPads()
{
    if (g_sonyScanThread) return;
    ScanSony();  // the first time synchronously: the game lists its devices right after
    g_sonyScanThread = CreateThread(nullptr, 0, SonyScanThread, nullptr, 0, nullptr);
}

SHORT StickAxis(BYTE v, bool invert)
{
    int s = (static_cast<int>(v) - 128) * 258;
    if (invert) s = -s;
    return static_cast<SHORT>(std::max(-32768, std::min(32767, s)));
}

bool ParseSony(WORD pid, const BYTE* r, DWORD n, XINPUT_GAMEPAD* out)
{
    if (n < 10) return false;
    bool dualSense = pid == 0x0ce6 || pid == 0x0df2;
    int b, sticks, b0, b1, b2, l2, r2;
    if (dualSense && (r[0] == 0x31 || (r[0] == 0x01 && n >= 64)))
    {
        b = r[0] == 0x31 ? 2 : 1;
        if (static_cast<DWORD>(b + 10) > n) return false;
        sticks = b, l2 = b + 4, r2 = b + 5, b0 = b + 7, b1 = b + 8, b2 = b + 9;
    }
    else if (r[0] == 0x01 || r[0] == 0x11)
    {
        b = r[0] == 0x11 ? 3 : 1;
        if (static_cast<DWORD>(b + 9) > n) return false;
        sticks = b, b0 = b + 4, b1 = b + 5, b2 = b + 6, l2 = b + 7, r2 = b + 8;
    }
    else
        return false;
    memset(out, 0, sizeof *out);
    out->sThumbLX = StickAxis(r[sticks], false);
    out->sThumbLY = StickAxis(r[sticks + 1], true);
    out->sThumbRX = StickAxis(r[sticks + 2], false);
    out->sThumbRY = StickAxis(r[sticks + 3], true);
    BYTE x0 = r[b0], x1 = r[b1], x2 = r[b2];
    static const WORD hat[8] = {XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT,
                                XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN,
                                XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT,
                                XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_UP};
    if ((x0 & 0x0f) < 8) out->wButtons |= hat[x0 & 0x0f];
    if (x0 & 0x10) out->wButtons |= XINPUT_GAMEPAD_X;  // square
    if (x0 & 0x20) out->wButtons |= XINPUT_GAMEPAD_A;  // cross
    if (x0 & 0x40) out->wButtons |= XINPUT_GAMEPAD_B;  // circle
    if (x0 & 0x80) out->wButtons |= XINPUT_GAMEPAD_Y;  // triangle
    if (x1 & 0x01) out->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (x1 & 0x02) out->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (x1 & 0x10) out->wButtons |= XINPUT_GAMEPAD_BACK;  // share / create
    if (x1 & 0x20) out->wButtons |= XINPUT_GAMEPAD_START;  // options
    if (x1 & 0x40) out->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
    if (x1 & 0x80) out->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
    if (x2 & 0x02) out->wButtons |= XINPUT_GAMEPAD_BACK;  // touchpad click
    out->bLeftTrigger = std::max<BYTE>(r[l2], (x1 & 0x04) ? 255 : 0);
    out->bRightTrigger = std::max<BYTE>(r[r2], (x1 & 0x08) ? 255 : 0);
    return true;
}

bool ReadSony(size_t index, XINPUT_GAMEPAD* out)
{
    std::shared_ptr<SonyPad> p;
    {
        std::lock_guard<std::mutex> lock(g_sonyMutex);
        if (index >= g_sony.size()) return false;
        p = g_sony[index];
    }
    std::lock_guard<std::mutex> lock(p->m);
    if (!p->length) return true;  // no report yet: neutral
    if (!ParseSony(p->pid, p->report.data(), p->length, out))
    {
        static LONG unknown;
        if (unknown++ < 5) Log("input: PlayStation pad: unknown report %02x (%lu bytes)", p->report[0], p->length);
        memset(out, 0, sizeof *out);
        return true;
    }
    // Diagnosis: the first report and every change of the buttons (limited).
    DWORD buttons = out->wButtons | (out->bLeftTrigger > 30 ? 0x10000u : 0) | (out->bRightTrigger > 30 ? 0x20000u : 0);
    static LONG logged;
    if ((!p->logged || buttons != p->lastButtons) && logged < 60)
    {
        logged++;
        const BYTE* r = p->report.data();
        Log("input: PlayStation pad %u: report %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x -> LX %d LY %d RX %d RY %d LT %u RT %u buttons %05lx",
            static_cast<unsigned>(index), r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], out->sThumbLX, out->sThumbLY,
            out->sThumbRX, out->sThumbRY, out->bLeftTrigger, out->bRightTrigger, buttons);
    }
    p->logged = true;
    p->lastButtons = buttons;
    return true;
}

// The pads the bridge offers, in order: connected XInput slots, then PlayStation pads. The n-th
// virtual pad reads the n-th of them, so a pad that is switched on later or moves to another
// slot keeps working. A pad without a controller behind it reads neutral.
struct PadSource
{
    int xinputSlot;  // -1: PlayStation pad sonyIndex
    size_t sonyIndex;
};

int PadSources(PadSource* out, int max)
{
    int n = 0;
    if (g_testPad)
    {
        out[n++] = {0, 0};
        return n;
    }
    if (g_xinputGetState)
        for (DWORD i = 0; i < XUSER_MAX_COUNT && n < max; i++)
        {
            XINPUT_STATE s;
            if (g_xinputGetState(i, &s) == ERROR_SUCCESS) out[n++] = {static_cast<int>(i), 0};
        }
    {
        std::lock_guard<std::mutex> lock(g_sonyMutex);
        for (size_t i = 0; i < g_sony.size() && n < max; i++) out[n++] = {-1, i};
    }
    return n;
}

bool GameInFront()
{
    if (g_testPad) return true;
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    return fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId();
}

bool ReadPad(int pad, XINPUT_GAMEPAD* out)
{
    memset(out, 0, sizeof *out);
    if (g_testPad)
    {
        if (pad != 0) return false;
        for (;;)
        {
            std::string spec;
            {
                std::lock_guard<std::mutex> lock(g_testMutex);
                if (g_scriptNext >= g_script.size() || GetTickCount() - g_scriptStart < g_script[g_scriptNext].first) break;
                spec = g_script[g_scriptNext++].second;
            }
            Log("test: pad script %s", spec.c_str());
            TestPadSet(spec.c_str());
        }
        std::lock_guard<std::mutex> lock(g_testMutex);
        if (g_testUntil && static_cast<int>(GetTickCount() - g_testUntil) >= 0)
        {
            memset(&g_testState, 0, sizeof g_testState);
            g_testUntil = 0;
        }
        *out = g_testState;
        return true;
    }
    PadSource sources[8];
    int n = PadSources(sources, 8);
    if (pad >= n) return false;
    XINPUT_GAMEPAD g{};
    if (sources[pad].xinputSlot >= 0)
    {
        XINPUT_STATE s;
        if (g_xinputGetState(static_cast<DWORD>(sources[pad].xinputSlot), &s) != ERROR_SUCCESS) return false;
        g = s.Gamepad;
    }
    else if (!ReadSony(sources[pad].sonyIndex, &g))
        return false;
    if (GameInFront()) *out = g;
    return true;
}

// Radial dead zone (XInput's recommended value) with rescaling, so small stick drift reads as
// centred and the usable range still reaches full deflection. Result in -1..1, y up.
void Stick(SHORT x, SHORT y, int deadZone, double* ox, double* oy)
{
    double fx = x / 32767.0, fy = y / 32767.0;
    double m = std::sqrt(fx * fx + fy * fy);
    double dz = deadZone / 32767.0;
    if (m <= dz)
    {
        *ox = *oy = 0;
        return;
    }
    double scaled = (std::min(m, 1.0) - dz) / (1.0 - dz);
    *ox = std::max(-1.0, std::min(1.0, fx / m * scaled));
    *oy = std::max(-1.0, std::min(1.0, fy / m * scaled));
}

// The objects of the pad, in DirectInput's order: axes, POV, buttons.
struct PadObject
{
    const GUID* type;
    DWORD diType;  // DIDFT_* with instance
    DWORD stateOfs;  // offset in DIJOYSTATE (our own state layout)
    char name[16];
};

std::vector<PadObject> BuildObjects()
{
    std::vector<PadObject> o;
    const GUID* axisGuids[kAxes] = {&GUID_XAxis, &GUID_YAxis, &GUID_ZAxis, &GUID_RzAxis};
    const DWORD axisOfs[kAxes] = {DIJOFS_X, DIJOFS_Y, DIJOFS_Z, DIJOFS_RZ};
    const char* axisNames[kAxes] = {"X Axis", "Y Axis", "Z Axis", "Z Rotation"};
    for (int i = 0; i < kAxes; i++)
    {
        PadObject p{axisGuids[i], static_cast<DWORD>(DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(i)), axisOfs[i], {}};
        strcpy_s(p.name, axisNames[i]);
        o.push_back(p);
    }
    PadObject pov{&GUID_POV, static_cast<DWORD>(DIDFT_POV | DIDFT_MAKEINSTANCE(0)), DIJOFS_POV(0), {}};
    strcpy_s(pov.name, "D-Pad");
    o.push_back(pov);
    for (int i = 0; i < kButtons; i++)
    {
        PadObject p{&GUID_Button, static_cast<DWORD>(DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(i)), static_cast<DWORD>(DIJOFS_BUTTON(i)), {}};
        strcpy_s(p.name, kButtonNames[i]);
        o.push_back(p);
    }
    return o;
}

const std::vector<PadObject>& Objects()
{
    static const std::vector<PadObject> objects = BuildObjects();
    return objects;
}

struct AxisRange
{
    LONG min = 0, max = 65535;
};

class VirtualPad : public IDirectInputDevice2A
{
public:
    explicit VirtualPad(int pad) : m_pad(pad) {}

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (!out) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDirectInputDeviceA) || IsEqualIID(riid, IID_IDirectInputDevice2A))
        {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG r = --m_refs;
        if (!r) delete this;
        return r;
    }

    // IDirectInputDeviceA
    HRESULT STDMETHODCALLTYPE GetCapabilities(LPDIDEVCAPS caps) override
    {
        if (!caps || (caps->dwSize != sizeof(DIDEVCAPS) && caps->dwSize != sizeof(DIDEVCAPS_DX3))) return DIERR_INVALIDPARAM;
        DWORD size = caps->dwSize;
        memset(caps, 0, size);
        caps->dwSize = size;
        caps->dwFlags = DIDC_ATTACHED;
        caps->dwDevType = DevType();
        caps->dwAxes = kAxes;
        caps->dwButtons = kButtons;
        caps->dwPOVs = kPovs;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumObjects(LPDIENUMDEVICEOBJECTSCALLBACKA cb, LPVOID ref, DWORD flags) override
    {
        if (!cb) return DIERR_INVALIDPARAM;
        for (size_t i = 0; i < Objects().size(); i++)
        {
            const PadObject& p = Objects()[i];
            if (flags != DIDFT_ALL && !(DIDFT_GETTYPE(p.diType) & DIDFT_GETTYPE(flags))) continue;
            DIDEVICEOBJECTINSTANCEA inst;
            Describe(i, &inst, sizeof inst);
            if (cb(&inst, ref) == DIENUM_STOP) break;
        }
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(REFGUID prop, LPDIPROPHEADER h) override
    {
        if (!h) return DIERR_INVALIDPARAM;
        if (&prop == &DIPROP_RANGE)
        {
            int axis = AxisFor(h);
            if (axis < 0) return DIERR_OBJECTNOTFOUND;
            auto* r = reinterpret_cast<DIPROPRANGE*>(h);
            r->lMin = m_range[axis].min;
            r->lMax = m_range[axis].max;
            return DI_OK;
        }
        if (&prop == &DIPROP_BUFFERSIZE)
        {
            reinterpret_cast<DIPROPDWORD*>(h)->dwData = m_bufferSize;
            return DI_OK;
        }
        if (&prop == &DIPROP_AXISMODE)
        {
            reinterpret_cast<DIPROPDWORD*>(h)->dwData = DIPROPAXISMODE_ABS;
            return DI_OK;
        }
        if (&prop == &DIPROP_DEADZONE || &prop == &DIPROP_SATURATION)
        {
            reinterpret_cast<DIPROPDWORD*>(h)->dwData = &prop == &DIPROP_DEADZONE ? 0 : 10000;
            return DI_OK;
        }
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE SetProperty(REFGUID prop, LPCDIPROPHEADER h) override
    {
        if (!h) return DIERR_INVALIDPARAM;
        if (&prop == &DIPROP_RANGE)
        {
            auto* r = reinterpret_cast<const DIPROPRANGE*>(h);
            if (r->lMin >= r->lMax) return DIERR_INVALIDPARAM;
            if (h->dwHow == DIPH_DEVICE)
            {
                for (auto& a : m_range) a = {r->lMin, r->lMax};
                return DI_OK;
            }
            int axis = AxisFor(h);
            if (axis < 0) return DIERR_OBJECTNOTFOUND;
            m_range[axis] = {r->lMin, r->lMax};
            return DI_OK;
        }
        if (&prop == &DIPROP_BUFFERSIZE)
        {
            m_bufferSize = reinterpret_cast<const DIPROPDWORD*>(h)->dwData;
            return DI_OK;
        }
        // Axis mode, dead zone, saturation, auto-centre: accepted; the bridge applies its own dead zone.
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE Acquire() override
    {
        if (m_acquired) return S_FALSE;
        m_acquired = true;
        Snapshot(&m_last);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE Unacquire() override
    {
        if (!m_acquired) return DI_NOEFFECT;
        m_acquired = false;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceState(DWORD size, LPVOID data) override
    {
        if (!data) return DIERR_INVALIDPARAM;
        if (!m_acquired) return DIERR_NOTACQUIRED;
        if (!m_format.empty() && size != m_dataSize) return DIERR_INVALIDPARAM;
        DIJOYSTATE s;
        Snapshot(&s);
        WriteFormatted(s, static_cast<BYTE*>(data), size);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceData(DWORD size, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD flags) override
    {
        if (!count) return DIERR_INVALIDPARAM;
        if (!m_acquired) return DIERR_NOTACQUIRED;
        if (!m_bufferSize) return DIERR_NOTBUFFERED;
        // Events are the differences to the state reported last, in object order.
        DIJOYSTATE now;
        Snapshot(&now);
        DWORD capacity = data ? *count : 0, n = 0;
        bool peek = (flags & DIGDD_PEEK) != 0;
        for (const PadObject& p : Objects())
        {
            DWORD a = Value(m_last, p), b = Value(now, p);
            if (a == b) continue;
            DWORD fmtOfs = FormatOffset(p.stateOfs);
            if (fmtOfs == DWORD(-1)) continue;
            if (data && n < capacity)
            {
                auto* e = reinterpret_cast<DIDEVICEOBJECTDATA*>(reinterpret_cast<BYTE*>(data) + n * size);
                memset(e, 0, size);
                e->dwOfs = fmtOfs;
                e->dwData = b;
                e->dwTimeStamp = GetTickCount();
                e->dwSequence = ++m_sequence;
            }
            else if (data)
                break;
            n++;
            if (!peek && data) memcpy(reinterpret_cast<BYTE*>(&m_last) + p.stateOfs, reinterpret_cast<const BYTE*>(&now) + p.stateOfs,
                                      (DIDFT_GETTYPE(p.diType) & DIDFT_BUTTON) ? 1 : 4);
        }
        if (!data && !peek) m_last = now;  // flush
        *count = n;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE SetDataFormat(LPCDIDATAFORMAT f) override
    {
        if (!f || !f->rgodf || f->dwObjSize != sizeof(DIOBJECTDATAFORMAT)) return DIERR_INVALIDPARAM;
        if (m_acquired) return DIERR_ACQUIRED;
        // Assign each entry of the game's format to the next free object of ours that matches it,
        // as DirectInput does.
        m_format.clear();
        std::vector<bool> used(Objects().size());
        for (DWORD i = 0; i < f->dwNumObjs; i++)
        {
            const DIOBJECTDATAFORMAT& d = f->rgodf[i];
            int match = -1;
            for (size_t k = 0; k < Objects().size() && match < 0; k++)
            {
                const PadObject& p = Objects()[k];
                if (used[k]) continue;
                if (d.pguid && !IsEqualGUID(*d.pguid, *p.type)) continue;
                if (!(DIDFT_GETTYPE(d.dwType) & DIDFT_GETTYPE(p.diType))) continue;
                DWORD inst = DIDFT_GETINSTANCE(d.dwType);
                if (inst != DIDFT_GETINSTANCE(DIDFT_ANYINSTANCE) && inst != DIDFT_GETINSTANCE(p.diType)) continue;
                match = static_cast<int>(k);
            }
            if (match >= 0) used[match] = true;
            m_format.push_back({d.dwOfs, match, (DIDFT_GETTYPE(d.dwType) & DIDFT_BUTTON) != 0, (DIDFT_GETTYPE(d.dwType) & DIDFT_POV) != 0});
        }
        m_dataSize = f->dwDataSize;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE SetEventNotification(HANDLE) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE SetCooperativeLevel(HWND, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE GetObjectInfo(LPDIDEVICEOBJECTINSTANCEA out, DWORD obj, DWORD how) override
    {
        if (!out || (out->dwSize != sizeof(DIDEVICEOBJECTINSTANCEA) && out->dwSize != sizeof(DIDEVICEOBJECTINSTANCE_DX3A)))
            return DIERR_INVALIDPARAM;
        for (size_t i = 0; i < Objects().size(); i++)
        {
            const PadObject& p = Objects()[i];
            bool hit = false;
            if (how == DIPH_BYOFFSET) hit = FormatOffset(p.stateOfs) == obj;
            else if (how == DIPH_BYID) hit = (p.diType & 0x00ffffff) == (obj & 0x00ffffff);
            if (!hit) continue;
            Describe(i, out, out->dwSize);
            return DI_OK;
        }
        return DIERR_OBJECTNOTFOUND;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceInfo(LPDIDEVICEINSTANCEA out) override
    {
        if (!out || (out->dwSize != sizeof(DIDEVICEINSTANCEA) && out->dwSize != sizeof(DIDEVICEINSTANCE_DX3A))) return DIERR_INVALIDPARAM;
        FillInstance(m_pad, out);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE RunControlPanel(HWND, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE, DWORD, REFGUID) override { return DI_OK; }

    // IDirectInputDevice2A: no force feedback
    HRESULT STDMETHODCALLTYPE CreateEffect(REFGUID, LPCDIEFFECT, LPDIRECTINPUTEFFECT* e, LPUNKNOWN) override
    {
        if (e) *e = nullptr;
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE EnumEffects(LPDIENUMEFFECTSCALLBACKA, LPVOID, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE GetEffectInfo(LPDIEFFECTINFOA, REFGUID) override { return DIERR_DEVICENOTREG; }
    HRESULT STDMETHODCALLTYPE GetForceFeedbackState(LPDWORD) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumCreatedEffectObjects(LPDIENUMCREATEDEFFECTOBJECTSCALLBACK, LPVOID, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE Escape(LPDIEFFESCAPE) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE Poll() override { return m_acquired ? DI_NOEFFECT : DIERR_NOTACQUIRED; }
    HRESULT STDMETHODCALLTYPE SendDeviceData(DWORD, LPCDIDEVICEOBJECTDATA, LPDWORD, DWORD) override { return DIERR_UNSUPPORTED; }

    static DWORD DevType() { return DIDEVTYPE_JOYSTICK | (DIDEVTYPEJOYSTICK_GAMEPAD << 8) | DIDEVTYPE_HID; }

    static void FillInstance(int pad, LPDIDEVICEINSTANCEA out)
    {
        DWORD size = out->dwSize;
        memset(out, 0, size);
        out->dwSize = size;
        out->guidInstance = PadInstanceGuid(pad);
        out->guidProduct = kProductGuid;
        out->dwDevType = DevType();
        sprintf_s(out->tszInstanceName, "Gamepad %d", pad + 1);
        strcpy_s(out->tszProductName, "Gamepad (XInput)");
        if (size == sizeof(DIDEVICEINSTANCEA))
        {
            out->wUsagePage = 0x01;  // generic desktop
            out->wUsage = 0x05;  // game pad
        }
    }

private:
    struct FormatEntry
    {
        DWORD ofs;  // in the game's data
        int object;  // index in Objects(), -1 = none of ours
        bool button, pov;
    };

    static DWORD Value(const DIJOYSTATE& s, const PadObject& p)
    {
        const BYTE* b = reinterpret_cast<const BYTE*>(&s) + p.stateOfs;
        if (DIDFT_GETTYPE(p.diType) & DIDFT_BUTTON) return *b;
        DWORD v;
        memcpy(&v, b, 4);
        return v;
    }

    int AxisFor(LPCDIPROPHEADER h) const
    {
        for (int i = 0; i < kAxes; i++)
        {
            const PadObject& p = Objects()[i];
            if ((h->dwHow == DIPH_BYOFFSET && FormatOffset(p.stateOfs) == h->dwObj) ||
                (h->dwHow == DIPH_BYID && (p.diType & 0x00ffffff) == (h->dwObj & 0x00ffffff)))
                return i;
        }
        return -1;
    }

    // Offset of one of our objects in the game's data format (identity before SetDataFormat).
    DWORD FormatOffset(DWORD stateOfs) const
    {
        if (m_format.empty()) return stateOfs;
        for (const FormatEntry& e : m_format)
            if (e.object >= 0 && Objects()[e.object].stateOfs == stateOfs) return e.ofs;
        return DWORD(-1);
    }

    void Describe(size_t index, LPDIDEVICEOBJECTINSTANCEA out, DWORD size) const
    {
        const PadObject& p = Objects()[index];
        memset(out, 0, size);
        out->dwSize = size;
        out->guidType = *p.type;
        out->dwOfs = FormatOffset(p.stateOfs);
        out->dwType = p.diType;
        out->dwFlags = (DIDFT_GETTYPE(p.diType) & DIDFT_AXIS) ? DIDOI_ASPECTPOSITION : 0;
        strcpy_s(out->tszName, p.name);
    }

    LONG Scale(int axis, double v) const  // v in -1..1
    {
        const AxisRange& r = m_range[axis];
        double span = static_cast<double>(r.max) - r.min;
        return static_cast<LONG>(std::lround(r.min + (v + 1.0) * 0.5 * span));
    }

    void Snapshot(DIJOYSTATE* s) const
    {
        memset(s, 0, sizeof *s);
        for (DWORD& pov : s->rgdwPOV) pov = 0xffffffff;
        XINPUT_GAMEPAD g;
        ReadPad(m_pad, &g);
        double lx, ly, rx, ry;
        Stick(g.sThumbLX, g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE, &lx, &ly);
        Stick(g.sThumbRX, g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE, &rx, &ry);
        bool menu = g_menuPointer.load();
        if (menu)
        {
            lx = ((g.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) ? 1.0 : 0.0) - ((g.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) ? 1.0 : 0.0);
            ly = ((g.wButtons & XINPUT_GAMEPAD_DPAD_UP) ? 1.0 : 0.0) - ((g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) ? 1.0 : 0.0);
            rx = ry = 0;  // the right stick scrolls the page
        }
        s->lX = Scale(0, lx);
        s->lY = Scale(1, -ly);  // DirectInput: down is positive
        s->lZ = Scale(2, rx);
        s->lRz = Scale(3, -ry);
        WORD pressed = g.wButtons & ~(kLeftTrigger | kRightTrigger);
        if (g.bLeftTrigger > kTriggerThreshold) pressed |= kLeftTrigger;
        if (g.bRightTrigger > kTriggerThreshold) pressed |= kRightTrigger;
        for (int i = 0; i < kButtons; i++)
            if (pressed & kButtonSources[i]) s->rgbButtons[i] = 0x80;
        bool up = g.wButtons & XINPUT_GAMEPAD_DPAD_UP, down = g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN;
        bool left = g.wButtons & XINPUT_GAMEPAD_DPAD_LEFT, right = g.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT;
        if (up && down) up = down = false;
        if (left && right) left = right = false;
        int dx = right - left, dy = up - down;
        if ((dx || dy) && !menu)
        {
            static const DWORD table[3][3] = {{22500, 18000, 13500}, {27000, 0xffffffff, 9000}, {31500, 0, 4500}};
            s->rgdwPOV[0] = table[dx + 1][dy + 1];
        }
    }

    void WriteFormatted(const DIJOYSTATE& s, BYTE* out, DWORD size) const
    {
        if (m_format.empty())
        {
            memcpy(out, &s, std::min<DWORD>(size, sizeof s));
            return;
        }
        memset(out, 0, size);
        for (const FormatEntry& e : m_format)
        {
            if (e.button)
            {
                if (e.ofs < size && e.object >= 0) out[e.ofs] = reinterpret_cast<const BYTE*>(&s)[Objects()[e.object].stateOfs];
                continue;
            }
            if (e.ofs + 4 > size) continue;
            DWORD v = e.pov ? 0xffffffff : 0;
            if (e.object >= 0) v = Value(s, Objects()[e.object]);
            memcpy(out + e.ofs, &v, 4);
        }
    }

    std::atomic<ULONG> m_refs{1};
    int m_pad;
    bool m_acquired = false;
    DWORD m_bufferSize = 0, m_dataSize = 0, m_sequence = 0;
    AxisRange m_range[kAxes];
    std::vector<FormatEntry> m_format;
    DIJOYSTATE m_last{};
};

// VID/PID pairs (MAKELONG(vid, pid), as in DirectInput's product GUID) of the XInput devices
// that are connected: their HID path contains "IG_".
std::set<DWORD> XInputProducts()
{
    std::set<DWORD> ids;
    UINT n = 0;
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != 0 || !n) return ids;
    std::vector<RAWINPUTDEVICELIST> list(n);
    UINT got = GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST));
    if (got == UINT(-1)) return ids;
    for (UINT i = 0; i < got; i++)
    {
        if (list[i].dwType != RIM_TYPEHID) continue;
        char name[512] = {};
        UINT len = sizeof name;
        if (GetRawInputDeviceInfoA(list[i].hDevice, RIDI_DEVICENAME, name, &len) == UINT(-1)) continue;
        std::string s = name;
        for (char& c : s) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
        if (s.find("IG_") == std::string::npos) continue;
        size_t v = s.find("VID_"), p = s.find("PID_");
        if (v == std::string::npos || p == std::string::npos) continue;
        DWORD vid = strtoul(s.substr(v + 4, 4).c_str(), nullptr, 16), pid = strtoul(s.substr(p + 4, 4).c_str(), nullptr, 16);
        ids.insert(MAKELONG(vid, pid));
    }
    return ids;
}

struct EnumContext
{
    LPDIENUMDEVICESCALLBACKA callback;
    LPVOID ref;
    std::set<DWORD> xinput;
    bool stopped = false;
    int hidden = 0;
};

BOOL CALLBACK FilterDevice(LPCDIDEVICEINSTANCEA inst, LPVOID ctx)
{
    auto* c = static_cast<EnumContext*>(ctx);
    // Test runs see the test pad only: a real controller on the PC must not join a team in a test.
    if (GET_DIDEVICE_TYPE(inst->dwDevType) == DIDEVTYPE_JOYSTICK &&
        (g_testPad || c->xinput.count(inst->guidProduct.Data1) || IsSonyPad(inst->guidProduct.Data1)))
    {
        c->hidden++;
        Log("input: %s %s", inst->tszInstanceName, g_testPad ? "hidden in the test run" : "handled by the gamepad bridge");
        return DIENUM_CONTINUE;
    }
    BOOL r = c->callback(inst, c->ref);
    if (r == DIENUM_STOP) c->stopped = true;
    return r;
}

HRESULT STDMETHODCALLTYPE HookEnumDevices(IDirectInputA* di, DWORD type, LPDIENUMDEVICESCALLBACKA cb, LPVOID ref, DWORD flags)
{
    if (!cb) return g_enumDevices(di, type, cb, ref, flags);
    EnumContext ctx{cb, ref, g_testPad ? std::set<DWORD>{} : XInputProducts()};
    HRESULT hr = g_enumDevices(di, type, &FilterDevice, &ctx, flags);
    if (FAILED(hr) || ctx.stopped) return hr;
    bool wantJoysticks = type == 0 || type == DIDEVTYPE_JOYSTICK;
    if (!wantJoysticks) return hr;
    // At least one pad, also with none connected yet: the game looks for devices only once, at
    // start, and "Gamepad 1" picks up the first pad that is switched on later.
    if (!g_testPad) StartSonyPads();
    PadSource sources[kMaxPads];
    int pads = std::max(1, PadSources(sources, kMaxPads));
    for (int i = 0; i < pads; i++)
    {
        DIDEVICEINSTANCEA inst;
        inst.dwSize = sizeof inst;
        VirtualPad::FillInstance(i, &inst);
        if (cb(&inst, ref) == DIENUM_STOP) break;
    }
    Log("input: device list with %d bridged gamepad(s)%s", pads, ctx.hidden ? ", Windows' own XInput devices hidden" : "");
    return hr;
}

HRESULT STDMETHODCALLTYPE HookCreateDevice(IDirectInputA* di, REFGUID guid, LPDIRECTINPUTDEVICEA* device, LPUNKNOWN outer)
{
    int pad = PadFromGuid(guid);
    if (pad < 0) return g_createDevice(di, guid, device, outer);
    if (!device) return DIERR_INVALIDPARAM;
    *device = new VirtualPad(pad);
    Log("input: gamepad %d opened", pad + 1);
    return DI_OK;
}

void PatchSlot(void* object, int slot, void* hook, void** original)
{
    void** vtable = *static_cast<void***>(object);
    DWORD old;
    VirtualProtect(&vtable[slot], sizeof(void*), PAGE_READWRITE, &old);
    *original = vtable[slot];
    vtable[slot] = hook;
    VirtualProtect(&vtable[slot], sizeof(void*), old, &old);
}

DWORD WINAPI MenuPointerThread(LPVOID);

HRESULT WINAPI HookDirectInputCreateA(HINSTANCE inst, DWORD version, LPDIRECTINPUTA* out, LPUNKNOWN outer)
{
    HRESULT hr = g_create(inst, version, out, outer);
    if (SUCCEEDED(hr) && out && *out && !g_slotsPatched)
    {
        // All IDirectInputA objects share one method table: patch it once (autokey.cpp patches
        // CreateDevice after us and calls on to this hook).
        g_slotsPatched = true;
        PatchSlot(*out, 3, reinterpret_cast<void*>(&HookCreateDevice), reinterpret_cast<void**>(&g_createDevice));
        PatchSlot(*out, 4, reinterpret_cast<void*>(&HookEnumDevices), reinterpret_cast<void**>(&g_enumDevices));
        CloseHandle(CreateThread(nullptr, 0, MenuPointerThread, nullptr, 0, nullptr));
    }
    return hr;
}

// Menus by pad. EA's HTML front end only knows mouse and (a little) keyboard, so a pad did
// nothing before the match. While a menu page is on screen and the game is in front, every pad
// of the bridge drives the mouse pointer: left stick or d-pad move it, A clicks, B is Esc,
// Start is Enter (both also skip the start sequence), the right stick scrolls. The game keeps
// reading the pad as well (e.g. the stick to join a team on the game setup screen).
// In test runs (STEELBLADES_TESTPAD) no real input is sent, only logged.
void SendKey(WORD vk)
{
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = vk;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

void SendMouse(DWORD flags, LONG data = 0)
{
    INPUT in = {};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = flags;
    in.mi.mouseData = static_cast<DWORD>(data);
    SendInput(1, &in, sizeof(INPUT));
}

DWORD WINAPI MenuPointerThread(LPVOID)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // FrontendSkipIntro talks to the page
    bool keysHeld = true;  // Esc/Space/Enter/left button, as a press only after a release
    WORD held = 0;  // buttons down in the last pass (any pad)
    double carryX = 0, carryY = 0, carryWheel = 0;
    bool active = false;
    LARGE_INTEGER freq, last;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    for (;;)
    {
        Sleep(8);
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double dt = std::min(0.05, static_cast<double>(now.QuadPart - last.QuadPart) / freq.QuadPart);
        last = now;
        bool on = GameInFront() && FrontendMenuVisible();
        if (on != active)
        {
            active = on;
            g_menuPointer = on;
            Log("input: pad menu pointer %s", on ? "on (menu on screen)" : "off");
            if (!on && (held & XINPUT_GAMEPAD_A) && !g_testPad) SendMouse(MOUSEEVENTF_LEFTUP);
            held = 0;  // a button held while the menu appears does not count as a press
            if (on)
                for (int pad = 0; pad < kMaxPads; pad++)
                {
                    XINPUT_GAMEPAD g;
                    if (!ReadPad(pad, &g)) break;
                    held |= g.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START);
                }
        }
        if (!on) continue;
        // The start sequence can be skipped with keyboard and mouse as well.
        bool keys = ((GetAsyncKeyState(VK_ESCAPE) | GetAsyncKeyState(VK_SPACE) | GetAsyncKeyState(VK_RETURN) |
                      GetAsyncKeyState(VK_LBUTTON)) & 0x8000) != 0;
        if (keys && !keysHeld && !g_testPad) FrontendSkipIntro();
        keysHeld = keys;
        WORD buttons = 0;
        double mx = 0, my = 0, wheel = 0;
        for (int pad = 0; pad < kMaxPads; pad++)
        {
            XINPUT_GAMEPAD g;
            if (!ReadPad(pad, &g)) break;
            buttons |= g.wButtons;
            double x, y, rx, ry;
            Stick(g.sThumbLX, g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE, &x, &y);
            Stick(g.sThumbRX, g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE, &rx, &ry);
            // Fine at small deflection, fast at full.
            mx += x * std::fabs(x) * 0.6 + x * 0.4;
            my -= y * std::fabs(y) * 0.6 + y * 0.4;
            wheel += ry;
        }
        WORD pressed = buttons & ~held, released = held & ~buttons;
        held = buttons;
        // Speed: full deflection crosses the screen height in about 0.9 s.
        RECT screen;
        GetWindowRect(GetForegroundWindow(), &screen);
        double speed = (screen.bottom - screen.top) * 1.1;
        carryX += mx * speed * dt;
        carryY += my * speed * dt;
        carryWheel += wheel * 6.0 * WHEEL_DELTA * dt;  // full deflection: 6 notches per second
        int dx = static_cast<int>(carryX), dy = static_cast<int>(carryY), dw = static_cast<int>(carryWheel / WHEEL_DELTA) * WHEEL_DELTA;
        carryX -= dx;
        carryY -= dy;
        carryWheel -= dw;
        if ((pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START)) && FrontendSkipIntro())
        {
            held |= XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START;  // no click or key on the next page
            continue;
        }
        if ((pressed & XINPUT_GAMEPAD_START) && FrontendStartButton())
        {
            held |= XINPUT_GAMEPAD_START;  // no Enter on the next page
            continue;
        }
        if (g_testPad)
        {
            if (pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START))
                Log("test: pad menu pointer would send %s", (pressed & XINPUT_GAMEPAD_A) ? "click" : (pressed & XINPUT_GAMEPAD_B) ? "Esc" : "Enter");
            continue;
        }
        if (dx || dy)
        {
            POINT p;
            GetCursorPos(&p);
            SetCursorPos(std::max(screen.left, std::min(screen.right - 1, p.x + dx)), std::max(screen.top, std::min(screen.bottom - 1, p.y + dy)));
            SendMouse(MOUSEEVENTF_MOVE);  // lets the page see the move (hover)
        }
        if (dw) SendMouse(MOUSEEVENTF_WHEEL, dw);
        if (pressed & XINPUT_GAMEPAD_A) SendMouse(MOUSEEVENTF_LEFTDOWN);
        if (released & XINPUT_GAMEPAD_A) SendMouse(MOUSEEVENTF_LEFTUP);
        if (pressed & XINPUT_GAMEPAD_B) SendKey(VK_ESCAPE);
        if (pressed & XINPUT_GAMEPAD_START) SendKey(VK_RETURN);
    }
}
}  // namespace

// Buttons held on any pad (loadscreen.cpp: "click to continue").
WORD PadButtonsAny()
{
    WORD b = 0;
    for (int pad = 0; pad < kMaxPads; pad++)
    {
        XINPUT_GAMEPAD g;
        if (!ReadPad(pad, &g)) break;
        b |= g.wButtons;
    }
    return b;
}

bool GameWindowInFront() { return GameInFront(); }

void TestPadSet(const char* spec)
{
    // "<buttons> [lx ly [seconds [rx ry]]]": buttons as A+B+LT+DUP+..., or "-" for none; sticks -1..1
    char names[128] = {};
    double lx = 0, ly = 0, seconds = 0, rx = 0, ry = 0;
    int n = sscanf_s(spec, "%127s %lf %lf %lf %lf %lf", names, static_cast<unsigned>(sizeof names), &lx, &ly, &seconds, &rx, &ry);
    if (n < 1) return;
    XINPUT_GAMEPAD g{};
    static const struct
    {
        const char* name;
        WORD mask;
    } map[] = {{"A", XINPUT_GAMEPAD_A},         {"B", XINPUT_GAMEPAD_B},           {"X", XINPUT_GAMEPAD_X},
               {"Y", XINPUT_GAMEPAD_Y},         {"LB", XINPUT_GAMEPAD_LEFT_SHOULDER}, {"RB", XINPUT_GAMEPAD_RIGHT_SHOULDER},
               {"BACK", XINPUT_GAMEPAD_BACK},   {"START", XINPUT_GAMEPAD_START},   {"LS", XINPUT_GAMEPAD_LEFT_THUMB},
               {"RS", XINPUT_GAMEPAD_RIGHT_THUMB}, {"DUP", XINPUT_GAMEPAD_DPAD_UP}, {"DDOWN", XINPUT_GAMEPAD_DPAD_DOWN},
               {"DLEFT", XINPUT_GAMEPAD_DPAD_LEFT}, {"DRIGHT", XINPUT_GAMEPAD_DPAD_RIGHT}};
    for (char* ctx = nullptr, *t = strtok_s(names, "+", &ctx); t; t = strtok_s(nullptr, "+", &ctx))
    {
        for (char* c = t; *c; c++) *c = static_cast<char>(toupper(static_cast<unsigned char>(*c)));
        if (!strcmp(t, "LT")) g.bLeftTrigger = 255;
        else if (!strcmp(t, "RT")) g.bRightTrigger = 255;
        for (const auto& m : map)
            if (!strcmp(t, m.name)) g.wButtons |= m.mask;
    }
    g.sThumbLX = static_cast<SHORT>(std::max(-1.0, std::min(1.0, lx)) * 32767);
    g.sThumbLY = static_cast<SHORT>(std::max(-1.0, std::min(1.0, ly)) * 32767);
    g.sThumbRX = static_cast<SHORT>(std::max(-1.0, std::min(1.0, rx)) * 32767);
    g.sThumbRY = static_cast<SHORT>(std::max(-1.0, std::min(1.0, ry)) * 32767);
    std::lock_guard<std::mutex> lock(g_testMutex);
    g_testState = g;
    g_testUntil = seconds > 0 ? (GetTickCount() + static_cast<DWORD>(seconds * 1000)) | 1 : 0;
}

void TestPadScript(const char* file)
{
    FILE* f = nullptr;
    if (fopen_s(&f, file, "rt") != 0 || !f)
    {
        Log("test: pad script %s not readable", file);
        return;
    }
    std::vector<std::pair<DWORD, std::string>> lines;
    char line[256];
    while (fgets(line, sizeof line, f))
    {
        double t;
        int used = 0;
        if (line[0] == '#' || sscanf_s(line, "%lf %n", &t, &used) < 1) continue;
        std::string spec = line + used;
        while (!spec.empty() && (spec.back() == '\n' || spec.back() == '\r')) spec.pop_back();
        lines.push_back({static_cast<DWORD>(t * 1000), spec});
    }
    fclose(f);
    std::lock_guard<std::mutex> lock(g_testMutex);
    g_script = lines;
    g_scriptNext = 0;
    g_scriptStart = GetTickCount();
    Log("test: pad script with %u steps", static_cast<unsigned>(lines.size()));
}

void InstallGamepad(HINSTANCE dll)
{
    char ini[MAX_PATH];
    DWORD n = GetModuleFileNameA(dll, ini, MAX_PATH);
    while (n > 0 && ini[n - 1] != '\\') n--;
    ini[n] = 0;
    strcat_s(ini, "steelblades.ini");
    char test[8] = {};
    g_testPad = GetEnvironmentVariableA("STEELBLADES_TESTPAD", test, sizeof test) && test[0] == '1';
    if (!g_testPad && !GetPrivateProfileIntA("input", "xinput", 1, ini))
    {
        Log("input: gamepad bridge off (steelblades.ini)");
        return;
    }
    if (!g_testPad)
    {
        HMODULE x = LoadLibraryA("xinput1_4.dll");
        if (!x) x = LoadLibraryA("xinput9_1_0.dll");
        if (x) g_xinputGetState = reinterpret_cast<GetStateFn>(GetProcAddress(x, "XInputGetState"));
        if (!g_xinputGetState)
        {
            Log("input: no XInput, gamepad bridge off");
            return;
        }
    }
    void* original = nullptr;
    if (PatchGameImport("DINPUT.dll", "DirectInputCreateA", reinterpret_cast<void*>(&HookDirectInputCreateA), &original))
        g_create = reinterpret_cast<CreateFn>(original);
    Log("input: gamepad bridge %s%s", g_create ? "on" : "not installed (DirectInputCreateA not found)", g_testPad ? " (test pad)" : "");
}
