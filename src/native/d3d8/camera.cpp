// Steel Blades camera: the Blades-of-Steel side view and its turn at the start of each period.
//
// 0x61F3C0 is EAGL::ViewPort::SetViewMatrix(const float m[16]) (thiscall, ret 4): it copies the
// view matrix to viewport+0x70; drawing (VP = V*P at +0xB0, 0x61EF60) and culling use that copy.
// The hook lets the camera orbit around the point of the ice it looks at (vertical axis through
// that point) before the copy, so the picture and the culling turn together.
// Viewport layout: +0x30 projection, +0x70 view, +0xB0 view*projection, +0x108 fov, +0x10C aspect.
//
// Period start (Steel Blades): when the players line up for the first faceoff of a period
// (0x79BA45 faceoff set-up 0 -> 1, clock 0x79BA34 = full period length, clock stopped 0x79BA46),
// the camera stands upright (turned 90 degrees, along the rink), holds, then turns smoothly into the
// side view. Meanwhile the simulation waits (0x5589D0, "simulation step due?", answers no), so
// the players stand at the faceoff; the puck drops after the turn. The step timer does not catch
// up after a pause (it restarts from the current time).
//
// Active in the Steel Blades profile (d3d8.dll under profiles\steelblades) or with
// STEELBLADES_SIDECAM=1.
// Diagnostics: STEELBLADES_CAMDUMP=1 logs the viewports and the game state block 0x79BA14.. .
// Test: STEELBLADES_CAMTEST=<degrees> holds the main camera turned by that angle.
// Test: STEELBLADES_SHORTPERIOD=<seconds>: once the clock runs in a period, it jumps to that time
// left (to reach the next period start quickly).
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mmsystem.h>
#include <intrin.h>
#include "d3d8impl.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace
{
void* g_viewports[8];
int g_viewportCount;
float g_testAngle;
bool g_testAngleSet;
float g_view[16];  // the adjusted matrix handed on to the game
bool g_sideCam;
volatile LONG g_freeze;  // 1: the simulation waits (turn in progress)

const DWORD kHoldMs = 1900, kTurnMs = 2400;  // first test: 0.9 s hold was too short
const float kUpright = 90.0f;
DWORD g_turnStart;  // 0: no turn
BYTE g_lastSetup;
bool g_scene;        // from the turn start until the puck drops: no player names and icons
bool g_voicePlayed;
char g_voicePath[MAX_PATH];

// "Blades of Steel!" (steelblades/voice1.wav in the game folder, put there by the launcher) while the
// camera turns. Not in silent test runs.
void PlayAnnouncer()
{
    if (g_voicePlayed || !g_voicePath[0]) return;
    g_voicePlayed = true;
    if (GetEnvironmentVariableA("STEELBLADES_MUTE", nullptr, 0)) return;
    if (GetFileAttributesA(g_voicePath) == INVALID_FILE_ATTRIBUTES) return;
    PlaySoundA(g_voicePath, nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
}

// The commentary waits until "Blades of Steel!" and the turn are over: from the start of a
// match (and from the end of each period) to the end of the turn into the side view, the
// play-by-play (speech channel 0) and the rink announcer (channel 1) stay silent.
// 0x5145C0 (cdecl, channel, volume) sets a channel's volume through 0x5142B0 (channel, volume,
// fade ms); no new line starts while the channel's volume option is 0 (0x526314 for the PBP
// option 0x78D580; rink speech 0x78D574). While held, both options are 0 and both channels silent.
const int kHeldChannels = 2;
int* const SpeechOption[kHeldChannels] = {reinterpret_cast<int*>(0x78D580), reinterpret_cast<int*>(0x78D574)};
int g_speechWanted[kHeldChannels] = {-1, -1};  // last volume the game asked for
int g_speechSaved[kHeldChannels];             // the options while held
bool g_speechHeld;
bool g_awaitTurn = true;  // a period has yet to start with the turn
using ChannelVolumeFn = int(__cdecl*)(int, int, int);
const ChannelVolumeFn ChannelVolume = reinterpret_cast<ChannelVolumeFn>(0x5142B0);

int __cdecl SpeechVolumeHook(int channel, int volume)
{
    if (channel >= 0 && channel < kHeldChannels)
    {
        g_speechWanted[channel] = volume;
        if (g_speechHeld) volume = 0;
    }
    return ChannelVolume(channel, volume, 0xFA);
}

void HoldCommentary(bool hold)
{
    if (hold == g_speechHeld) return;
    g_speechHeld = hold;
    for (int c = 0; c < kHeldChannels; c++)
        if (hold)
        {
            g_speechSaved[c] = *SpeechOption[c];
            *SpeechOption[c] = 0;
            ChannelVolume(c, 0, 0);  // at once, no fade
        }
        else
        {
            *SpeechOption[c] = g_speechSaved[c];
            ChannelVolume(c, g_speechWanted[c] >= 0 ? g_speechWanted[c] : g_speechSaved[c], 0xFA);
        }
    Log("camera: commentary %s", hold ? "held" : "on again");
}

short GameClock() { return *reinterpret_cast<const short*>(0x79BA34); }
short GamePeriod() { return *reinterpret_cast<const short*>(0x79BA38); }
BYTE FaceoffSetup() { return *reinterpret_cast<const BYTE*>(0x79BA45); }
BYTE ClockStopped() { return *reinterpret_cast<const BYTE*>(0x79BA46); }
short PeriodLength() { return reinterpret_cast<short(__cdecl*)()>(0x4A14E0)(); }

// The turn angle now: 0 = side view. Starts a turn at the first faceoff of a period.
float TurnAngle()
{
    BYTE setup = FaceoffSetup();
    if (setup && !g_lastSetup && ClockStopped() && GameClock() == PeriodLength())
    {
        g_turnStart = GetTickCount();
        g_scene = true;
        g_voicePlayed = false;
        InterlockedExchange(&g_freeze, 1);
        g_awaitTurn = true;
        HoldCommentary(true);
        Log("camera: period %d starts: upright, then the turn into the side view", GamePeriod() + 1);
    }
    g_lastSetup = setup;
    if (g_scene && !g_turnStart && !ClockStopped()) g_scene = false;  // the puck has dropped
    if (!g_turnStart) return 0.0f;
    DWORD t = GetTickCount() - g_turnStart;
    if (t < kHoldMs) return kUpright;
    PlayAnnouncer();
    if (t >= kHoldMs + kTurnMs)
    {
        g_turnStart = 0;
        InterlockedExchange(&g_freeze, 0);
        g_awaitTurn = false;
        HoldCommentary(false);
        Log("camera: turn done, side view");
        return 0.0f;
    }
    float x = static_cast<float>(t - kHoldMs) / kTurnMs;
    float ease = x * x * (3.0f - 2.0f * x);  // smoothstep: slow start, slow end
    return kUpright * (1.0f - ease);
}

// 0x5589D0 (cdecl): "is a simulation step due?". While the camera turns: no.
__declspec(naked) void StepDueHook()
{
    __asm {
        cmp g_freeze, 0
        jne hold_step
        mov eax, dword ptr ds:[0x7B3D90]  // the replaced instruction
        push 0x5589D5
        ret
    hold_step:
        xor eax, eax
        ret
    }
}

bool DumpWanted()
{
    static int wanted = -1;
    if (wanted < 0) wanted = GetEnvironmentVariableA("STEELBLADES_CAMDUMP", nullptr, 0) ? 1 : 0;
    return wanted == 1;
}

// Row-vector 4x4 product (D3D convention): r = a * b.
void Mul(const float* a, const float* b, float* r)
{
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            r[i * 4 + j] = a[i * 4 + 0] * b[0 * 4 + j] + a[i * 4 + 1] * b[1 * 4 + j] + a[i * 4 + 2] * b[2 * 4 + j] + a[i * 4 + 3] * b[3 * 4 + j];
}

// The main game view: a perspective viewport with a normal field of view (others: HUD, effects).
bool IsMainView(const BYTE* vp)
{
    float fov = *reinterpret_cast<const float*>(vp + 0x108);
    return fov > 20.0f && fov < 130.0f;
}

// m: world -> view (row vectors). Orbits the camera by `degrees` around the vertical (y) axis
// through the point of the ice (y = 0) in the middle of the picture.
bool Orbit(const float* m, float degrees, float* out)
{
    // eye = -T * R^T, forward (view -z) in world = -(R[0][2], R[1][2], R[2][2])
    const float tx = m[12], ty = m[13], tz = m[14];
    float ex = -(tx * m[0] + ty * m[1] + tz * m[2]);
    float ey = -(tx * m[4] + ty * m[5] + tz * m[6]);
    float ez = -(tx * m[8] + ty * m[9] + tz * m[10]);
    float fx = -m[2], fy = -m[6], fz = -m[10];
    if (fy > -0.05f) return false;  // not looking down at the ice
    float t = -ey / fy;
    float px = ex + fx * t, pz = ez + fz * t;
    float a = degrees * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
    // A(w) = (w - p) * Ry(-a) + p ; V' = A * V
    float A[16] = {c, 0, s, 0,  0, 1, 0, 0,  -s, 0, c, 0,  0, 0, 0, 1};
    A[12] = px - (px * c - pz * s);
    A[14] = pz - (px * s + pz * c);
    Mul(A, m, out);
    return true;
}
}  // namespace

void CameraNoteViewport(void* viewport)
{
    if (!DumpWanted()) return;
    for (int i = 0; i < g_viewportCount; i++)
        if (g_viewports[i] == viewport) return;
    if (g_viewportCount < 8)
    {
        g_viewports[g_viewportCount++] = viewport;
        Log("camera: viewport %p", viewport);
    }
}

// The clock runs (play is on).
bool ClockRunning() { return !ClockStopped(); }

// Player names and their icons are placed with the game's own camera: while the camera is turned
// they would sit in the wrong places. They stay hidden from the turn start until the puck drops.
// True in the Steel Blades profile (side view on).
bool CameraSteelBlades() { return g_sideCam; }

bool CameraHidesLabels() { return g_scene || FightCameraActive(); }

// Frames presented, and the last one that drew the match (main game view).
LONG g_frames, g_matchFrame = -10;
bool CameraInMatch() { return g_frames - g_matchFrame <= 1; }

// View * projection of the main game viewport as last drawn (for overlays), or null.
BYTE* g_mainViewport;
const float* CameraMainViewProj()
{
    return g_mainViewport ? reinterpret_cast<const float*>(g_mainViewport + 0xB0) : nullptr;
}

// ---- Blades of Steel fight camera: a side view of the two fighters at chest height, looking
// across the line between them so that the home fighter stands left; it turns with them and
// follows their middle only slowly. The lens comes from the game's own projection (FightProjection).
namespace
{
float g_fightView[16];
bool g_fightViewOn;
DWORD g_fightViewTime;
// The game's fight camera uses a long lens (horizontal field of view 4..30 degrees, near plane
// ~500). With the projection hook (0x5CE3A6 -> FightProjection) the fight gets a normal lens and
// a near plane of 50 from the game's own projection set-up (0x61ECC0), so drawing and the game's
// culling (its frustum data is computed there from the field of view) agree. Without it (hook
// not applied) the view space is scaled instead, which makes the culling drop near boards and ice.
bool g_fightProjection;
const float kLens = 2.4f;  // vertical scale of the fight picture (about 45 degrees)

float Dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void Normalize3(float* v)
{
    float l = sqrtf(Dot3(v, v));
    if (l > 1e-6f)
        for (int i = 0; i < 3; i++) v[i] /= l;
}

// m: the game's view (for its handedness), viewport: for the projection's vertical scale.
float g_fighters[2][3];
bool g_fightersKnown;
int g_fightersField = -1;  // which position field of the player objects (fight.cpp) is right

// Where the fight is. NHL 2004's fight camera aims at the fighters' middle at a height of about
// 195 (checked against the fighters' positions: 15..35 units off during the fight). Of the
// positions in the player objects (two layouts, fight.cpp) the pair whose middle lies near that
// aim is taken and kept; without one (goalies), the aim itself; without a usable aim, false.
bool FightPlace(const float* m, float* mx, float* mz)
{
    float ex = -(m[12] * m[0] + m[13] * m[1] + m[14] * m[2]), ey = -(m[12] * m[4] + m[13] * m[5] + m[14] * m[6]),
          ez = -(m[12] * m[8] + m[13] * m[9] + m[14] * m[10]);
    float fx = -m[2], fy = -m[6], fz = -m[10];
    bool aim = false;
    float ax = 0, az = 0;
    const float kAimY = 195.0f;
    if (fy < -0.02f && ey > kAimY)
    {
        float t = (kAimY - ey) / fy;
        ax = ex + fx * t;
        az = ez + fz * t;
        aim = t > 0 && t < 8000 && fabsf(ax) < 2200 && fabsf(az) < 4600;
    }
    // a field that once matched the aim stays the fighters' position for the rest of the fight
    // (the intro shots of the game's camera are not centred on the fighters)
    float pairs[2][2][3];
    bool valid[2];
    FightPositionCandidates(pairs, valid);
    if (g_fightersField >= 0 && !valid[g_fightersField]) g_fightersField = -1;
    if (g_fightersField < 0 && aim)
    {
        float bestD = 300.0f * 300.0f;
        for (int c = 0; c < 2; c++)
        {
            if (!valid[c]) continue;
            float cx = (pairs[c][0][0] + pairs[c][1][0]) * 0.5f, cz = (pairs[c][0][2] + pairs[c][1][2]) * 0.5f;
            float d = (cx - ax) * (cx - ax) + (cz - az) * (cz - az);
            if (d < bestD)
            {
                bestD = d;
                g_fightersField = c;
            }
        }
    }
    // without an aim (or none close enough): a single usable position field is taken as it is
    if (g_fightersField < 0 && valid[0] != valid[1]) g_fightersField = valid[0] ? 0 : 1;
    g_fightersKnown = g_fightersField >= 0;
    if (g_fightersKnown)
    {
        memcpy(g_fighters, pairs[g_fightersField], sizeof g_fighters);
        *mx = (g_fighters[0][0] + g_fighters[1][0]) * 0.5f;
        *mz = (g_fighters[0][2] + g_fighters[1][2]) * 0.5f;
        return true;
    }
    if (aim)
    {
        *mx = ax;
        *mz = az;
        return true;
    }
    return false;
}

// m: the game's view (for its handedness and aim), viewport: for the projection's vertical scale.
// The camera looks across the line between the fighters, so that the home fighter (fighter 0)
// always stands on the left and the away fighter on the right, and turns with them when they
// circle each other (time constant 0.35 s). While their positions are not known it looks
// towards the nearer side boards as before.
bool FightView(const BYTE* viewport, const float* m, float* out)
{
    static float tx, tz, yaw;
    static bool yawFromFighters;
    if (!g_fightViewOn || GetTickCount() - g_fightViewTime > 700)  // a new fight
    {
        g_fightersKnown = false;
        g_fightersField = -1;
    }
    float mx, mz;
    if (!FightPlace(m, &mx, &mz))
    {
        if (!g_fightViewOn) return false;
        mx = tx;  // keep the last place
        mz = tz;
    }
    // the game's view may be mirrored (negative determinant): ours is mirrored the same way below,
    // which also swaps left and right of the look direction
    float det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
    // look direction (x, z) that puts the home fighter left: perpendicular to home -> away
    bool fromFighters = false;
    float want = 0.0f;
    if (g_fightersKnown)
    {
        float ax = g_fighters[1][0] - g_fighters[0][0], az = g_fighters[1][2] - g_fighters[0][2];
        if (ax * ax + az * az > 25.0f * 25.0f)
        {
            float s = det < 0 ? -1.0f : 1.0f;
            want = atan2f(-s * ax, s * az);  // direction (s*az, -s*ax) as (cos, sin)
            fromFighters = true;
        }
    }
    DWORD now = GetTickCount();
    bool newFight = !g_fightViewOn || now - g_fightViewTime > 700;
    // the fight itself begins (state 4; the intro before it is not shown): cut, no catching up
    static int lastState;
    int state = FightStateNow();
    bool cut = state == 4 && lastState != 4;
    lastState = state;
    if (cut && !newFight)
    {
        tx = mx;
        tz = mz;
        yawFromFighters = false;
        Log("camera: fight begins, cut to the fighters");
    }
    if (newFight)
    {
        tx = mx;
        tz = mz;
        yawFromFighters = false;
        if (!fromFighters)
        {
            // towards the nearer side boards; near the middle of the ice, from the side the game
            // camera looks from
            float side = fabsf(mx) > 150.0f ? (mx > 0 ? 1.0f : -1.0f) : (-m[2] >= 0 ? 1.0f : -1.0f);
            yaw = side > 0 ? 0.0f : 3.14159265f;
        }
        Log("camera: fight camera on (fight at %.0f %.0f, %s)", mx, mz, fromFighters ? "home fighter left" : "fighters not known yet");
    }
    else
    {
        float k = 1.0f - expf(-static_cast<float>(now - g_fightViewTime) / 1500.0f);
        tx += (mx - tx) * k;
        tz += (mz - tz) * k;
    }
    if (fromFighters)
    {
        if (!yawFromFighters)
        {
            yaw = want;  // the first known positions: straight into place, no swing
            yawFromFighters = true;
            if (!newFight) Log("camera: fight camera: fighters found, home fighter left");
        }
        else
        {
            float delta = want - yaw;
            while (delta > 3.14159265f) delta -= 6.2831853f;
            while (delta < -3.14159265f) delta += 6.2831853f;
            float k = 1.0f - expf(-static_cast<float>(now - g_fightViewTime) / 350.0f);
            yaw += delta * k;
        }
    }
    g_fightViewTime = now;
    g_fightViewOn = true;
    // NHL 2004's fight camera zooms in with a long lens (vertical field of view down to ~12
    // degrees). Seen through it, our camera would have to stand in the crowd. Scaling view x and y
    // by kLens / (the game's y scale) gives the picture of a normal lens (about 45 degrees) instead.
    // At the fighters the picture is 560 units high, the camera level at 118: the fighters fill
    // about half of the framed picture and stand in its lower part, as in Blades of Steel.
    float yScale = *reinterpret_cast<const float*>(viewport + 0x30 + 5 * 4);
    if (!(yScale > 0.3f && yScale < 40.0f)) yScale = 1.73f;
    const float kVisibleHeight = 560.0f, kEyeY = 118.0f, kTargetY = 118.0f;
    float lens = g_fightProjection ? 1.0f : kLens / yScale;
    float d = kVisibleHeight * 0.5f * kLens;
    float lx = cosf(yaw), lz = sinf(yaw);
    float eye[3] = {tx - lx * d, kEyeY, tz - lz * d}, target[3] = {tx, kTargetY, tz};
    // right-handed look-at like the game's own views (they look along view -z)
    float z[3] = {eye[0] - target[0], eye[1] - target[1], eye[2] - target[2]};
    Normalize3(z);
    float x[3] = {z[2], 0.0f, -z[0]};  // up x z with up = (0,1,0)
    Normalize3(x);
    float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    if (det < 0)
        for (float& c : x) c = -c;
    float r[16] = {x[0], y[0], z[0], 0, x[1], y[1], z[1], 0, x[2], y[2], z[2], 0, -Dot3(x, eye), -Dot3(y, eye), -Dot3(z, eye), 1};
    // The long lens also has a far near plane (about 500 units): the ice in front of our much
    // closer camera would be cut away. Scaling the whole view space by k leaves the picture as it is
    // but makes every depth k times larger, so the near plane acts at 1/k of its distance (~120).
    // The far plane (24000) then acts at 1/k as well and must stay beyond the crowd (5000).
    const float* proj = reinterpret_cast<const float*>(viewport + 0x30);
    float k = 1.0f;
    if (!g_fightProjection && proj[11] < -0.5f && proj[10] < -1.0f && proj[14] < 0.0f)
    {
        float nearZ = proj[14] / proj[10], farZ = proj[14] / (proj[10] + 1.0f);
        k = nearZ / 120.0f;
        if (k > farZ / 5000.0f) k = farZ / 5000.0f;
        if (k < 1.0f) k = 1.0f;
    }
    for (int row = 0; row < 4; row++)
    {
        r[row * 4 + 0] *= lens * k;
        r[row * 4 + 1] *= lens * k;
        r[row * 4 + 2] *= k;
    }
    memcpy(out, r, sizeof r);
    memcpy(g_fightView, r, sizeof r);
    static DWORD lastLog;
    if (DumpWanted() && now - lastLog > 1000)
    {
        lastLog = now;
        float gex = -(m[12] * m[0] + m[13] * m[1] + m[14] * m[2]), gey = -(m[12] * m[4] + m[13] * m[5] + m[14] * m[6]),
              gez = -(m[12] * m[8] + m[13] * m[9] + m[14] * m[10]);
        Log("camera: fight view: game eye %.0f %.0f %.0f fwd %.2f %.2f %.2f det %.2f | ours eye %.0f %.0f %.0f target %.0f %.0f %.0f | "
            "place %.0f %.0f (%s) fighters %.0f %.0f / %.0f %.0f yScale %.2f fov %.1f depth scale %.2f",
            gex, gey, gez, -m[2], -m[6], -m[10], det, eye[0], eye[1], eye[2], target[0], target[1], target[2], mx, mz,
            g_fightersKnown ? "fighters" : "camera aim", g_fighters[0][0], g_fighters[0][2], g_fighters[1][0], g_fighters[1][2], yScale,
            *reinterpret_cast<const float*>(viewport + 0x108), k);
    }
    return true;
}
}  // namespace

bool CameraFightFighters(float a[3], float b[3])
{
    if (!g_fightViewOn || !g_fightersKnown || !FightCameraActive()) return false;
    memcpy(a, g_fighters[0], sizeof g_fighters[0]);
    memcpy(b, g_fighters[1], sizeof g_fighters[1]);
    return true;
}

bool CameraFightScreenX(const float p[3], float* x)
{
    if (!g_fightViewOn || !FightCameraActive()) return false;
    const float* v = g_fightView;
    *x = p[0] * v[0] + p[1] * v[4] + p[2] * v[8] + v[12];
    return true;
}

const float* __stdcall CameraAdjustView(BYTE* viewport, const float* m)
{
    // Classic: only notes that a match is drawn (corner overlays, device8.cpp HudCorner); the view stays
    if (!g_sideCam && !g_testAngleSet)
    {
        if (IsMainView(viewport) && m[6] >= 0.05f) g_matchFrame = g_frames;
        return m;
    }
    // fight camera (Blades of Steel): the game's fight views may look level or up, so this comes
    // before the "looks down at the ice" test; HUD viewports have an identity view (no offset)
    float fov = *reinterpret_cast<const float*>(viewport + 0x108);
    // (the game's close-ups in the fight intro use the main viewport with a field of view of a
    // few degrees)
    if (FightCameraActive() && (viewport == g_mainViewport || (fov > 5.0f && fov < 130.0f)) && fabsf(m[12]) + fabsf(m[13]) + fabsf(m[14]) > 1.0f)
    {
        g_mainViewport = viewport;
        g_matchFrame = g_frames;
        if (FightView(viewport, m, g_view)) return g_view;
        static DWORD lastMiss;
        if (GetTickCount() - lastMiss > 1000)
        {
            lastMiss = GetTickCount();
            Log("camera: fight camera: the fight's place is not known yet, the game's camera stays");
        }
    }
    else if (g_fightViewOn && !FightCameraActive())
    {
        g_fightViewOn = false;
        Log("camera: fight camera off");
    }
    // the game camera looks down at the ice; HUD viewports have the same field of view but an
    // identity view
    if (!IsMainView(viewport) || m[6] < 0.05f) return m;
    g_mainViewport = viewport;
    g_matchFrame = g_frames;
    if (DumpWanted())
    {
        static int logged;
        if (logged < 60 && *reinterpret_cast<const short*>(0x79BA34) < 1190 && *reinterpret_cast<const short*>(0x79BA34) > 0)
        {
            logged++;
            Log("camera: setview vp %p fov %.1f from %p  row0 %.3f %.3f %.3f  row1 %.3f %.3f %.3f  t %.0f %.0f %.0f", viewport,
                *reinterpret_cast<const float*>(viewport + 0x108), _ReturnAddress(), m[0], m[1], m[2], m[4], m[5], m[6], m[12], m[13], m[14]);
        }
    }
    float angle = g_testAngleSet ? g_testAngle : TurnAngle();
    if (angle == 0.0f || !Orbit(m, angle, g_view)) return m;
    return g_view;
}

// 0x61ECC0 EAGL viewport projection (thiscall: field of view in degrees, horizontal; aspect;
// near; far), called once a frame for the main viewport at 0x5CE3A6 after the view is set.
float g_lastProjectionArg;  // the main viewport's last field of view argument (game's or ours)

void __stdcall FightProjection(BYTE* viewport, float* args)
{
    if (!g_fightProjection || viewport != g_mainViewport) return;
    if (!FightCameraActive())
    {
        g_lastProjectionArg = args[0];
        return;
    }
    // the picture's vertical scale is (viewport factor) / tan(fov / 2); the factor (about the
    // aspect ratio) from the projection the viewport has now
    // aspect ratio from the projection the viewport has now. The argument is widened on the way
    // (4:3 -> the viewport's shape, measured: tan(stored / 2) = 4/3 tan(argument / 2)); the ratio
    // is taken from the last call's argument and result.
    const float rad = 3.14159265f / 180.0f;
    float lastArg = g_lastProjectionArg;
    float fovNow = *reinterpret_cast<const float*>(viewport + 0x108);
    float yScaleNow = *reinterpret_cast<const float*>(viewport + 0x30 + 5 * 4);
    float factor = yScaleNow * tanf(fovNow * 0.5f * rad);
    if (!(factor > 0.3f && factor < 5.0f)) factor = 16.0f / 9.0f;
    float widen = lastArg > 1.0f ? tanf(fovNow * 0.5f * rad) / tanf(lastArg * 0.5f * rad) : 4.0f / 3.0f;
    if (!(widen > 0.5f && widen < 3.0f)) widen = 4.0f / 3.0f;
    float fov = 2.0f * atanf(factor / (kLens * widen)) / rad;
    g_lastProjectionArg = fov;
    static DWORD lastLog;
    if (DumpWanted() && GetTickCount() - lastLog > 3000)
    {
        lastLog = GetTickCount();
        Log("camera: fight projection: game fov %.1f near %.0f far %.0f -> fov %.1f near 50 (factor %.2f, widened %.2f, y scale now %.2f)", args[0],
            args[2], args[3], fov, factor, widen, yScaleNow);
    }
    args[0] = fov;
    args[2] = 50.0f;
    if (args[3] < 8000.0f) args[3] = 8000.0f;
}

namespace
{
__declspec(naked) void ProjectionHook()
{
    __asm {
        push ecx                    // viewport (kept)
        lea eax, [esp + 8]          // the four arguments
        push eax
        push ecx
        call FightProjection
        pop ecx
        mov eax, 0x61ECC0
        jmp eax
    }
}

__declspec(naked) void SetViewHook()
{
    __asm {
        push ecx                    // viewport (kept)
        push dword ptr [esp + 8]    // matrix
        push ecx
        call CameraAdjustView       // eax = matrix to use
        pop ecx
        mov [esp + 4], eax
        push esi                    // the replaced instructions
        mov esi, [esp + 8]
        mov edx, 0x61F3C5
        jmp edx
    }
}
}  // namespace

void CameraInstall()
{
    char v[16] = {};
    if (GetEnvironmentVariableA("STEELBLADES_CAMTEST", v, sizeof v))
    {
        g_testAngle = static_cast<float>(atof(v));
        g_testAngleSet = true;
    }
    char path[MAX_PATH] = {};
    GetModuleFileNameA(reinterpret_cast<HMODULE>(&__ImageBase), path, MAX_PATH);
    g_sideCam = strstr(_strlwr(path), "\\profiles\\steelblades\\") != nullptr ||
                GetEnvironmentVariableA("STEELBLADES_SIDECAM", nullptr, 0) != 0;
    LoadScreenInstall(true);  // both games: shorter bar, waits for a button (loadscreen.cpp)
    ScoreClockInstall();      // both games: the score clock design (clock.cpp)
    static const BYTE entry[] = {0x56, 0x8B, 0x74, 0x24, 0x08};
    if (!g_testAngleSet && !g_sideCam)
    {
        // Classic: the view hook only tells when a match is drawn (CameraInMatch)
        InstallHook(0x61F3C0, entry, sizeof entry, reinterpret_cast<void*>(&SetViewHook), "match view (classic: observe only)");
        return;
    }
    DWORD n = GetModuleFileNameA(reinterpret_cast<HMODULE>(&__ImageBase), g_voicePath, MAX_PATH);
    while (n > 0 && g_voicePath[n - 1] != '\\') n--;
    g_voicePath[n] = 0;
    strcat_s(g_voicePath, "steelblades\\voice1.wav");
    Log("camera: Steel Blades side view %s", g_sideCam ? "on" : "off (test angle only)");
    ArrowInstall(g_sideCam);
    InstallHook(0x61F3C0, entry, sizeof entry, reinterpret_cast<void*>(&SetViewHook), "camera (side view turn)");
    static const BYTE stepEntry[] = {0xA1, 0x90, 0x3D, 0x7B, 0x00};
    if (g_sideCam && !g_testAngleSet)
    {
        InstallHook(0x5589D0, stepEntry, sizeof stepEntry, reinterpret_cast<void*>(&StepDueHook), "camera turn: simulation waits");
        static const BYTE speechEntry[] = {0x8B, 0x44, 0x24, 0x08, 0x8B, 0x4C, 0x24, 0x04};
        InstallHook(0x5145C0, speechEntry, sizeof speechEntry, reinterpret_cast<void*>(&SpeechVolumeHook), "camera turn: commentary waits");
        // fight camera: the game's projection call for the main viewport goes through FightProjection
        BYTE* site = reinterpret_cast<BYTE*>(0x5CE3A6);
        if (site[0] == 0xE8 && 0x5CE3A6 + 5 + *reinterpret_cast<INT32*>(site + 1) == 0x61ECC0)
        {
            DWORD old;
            INT32 rel = static_cast<INT32>(reinterpret_cast<BYTE*>(&ProjectionHook) - (site + 5));
            if (VirtualProtect(site + 1, 4, PAGE_EXECUTE_READWRITE, &old))
            {
                *reinterpret_cast<INT32*>(site + 1) = rel;
                VirtualProtect(site + 1, 4, old, &old);
                FlushInstructionCache(GetCurrentProcess(), site, 5);
                g_fightProjection = true;
            }
        }
        Log("patch fight camera lens (projection 0x5CE3A6): %s", g_fightProjection ? "applied" : "NOT applied");
    }
}

// Test pictures of the turn (STEELBLADES_CAMSHOTS=1): the file name of the next picture, or null.
const char* CameraShotDue()
{
    static int wanted = -1;
    if (wanted < 0) wanted = GetEnvironmentVariableA("STEELBLADES_CAMSHOTS", nullptr, 0) ? 1 : 0;
    static DWORD lastStart;
    static int next;
    static char name[48];
    static const DWORD at[] = {kHoldMs / 2, kHoldMs + kTurnMs / 4, kHoldMs + kTurnMs / 2, kHoldMs + kTurnMs * 3 / 4, kHoldMs + kTurnMs + 1500};
    if (!wanted) return nullptr;
    static DWORD start;
    if (g_turnStart && g_turnStart != lastStart)
    {
        lastStart = start = g_turnStart;
        next = 0;
    }
    if (!start || next >= 5 || GetTickCount() - start < at[next]) return nullptr;
    sprintf_s(name, "turn-p%d-%d.bmp", GamePeriod() + 1, next++);
    return name;
}

// Test only: shortens each period once the clock runs (STEELBLADES_SHORTPERIOD).
void ShortenPeriodForTest()
{
    static int seconds = -1;
    static int donePeriod = -1;
    if (seconds < 0)
    {
        char v[16] = {};
        seconds = GetEnvironmentVariableA("STEELBLADES_SHORTPERIOD", v, sizeof v) ? atoi(v) : 0;
    }
    if (!seconds || ClockStopped() || GamePeriod() == donePeriod) return;
    short clock = GameClock();
    if (clock <= seconds || clock >= PeriodLength()) return;
    *reinterpret_cast<short*>(0x79BA34) = static_cast<short>(seconds);
    donePeriod = GamePeriod();
    Log("camera: test: period %d clock %d -> %d s", donePeriod + 1, clock, seconds);
}

// The pause menu: the main loop's "paused" flag (0x791118 = 1, set at 0x415919, cleared at
// 0x4160F2; found with a memory scan, steady through stoppages, fights and the camera turn).
// It is set before the menu fades in, so overlays go at once; after the pause they wait until
// the menu has faded out (400 ms).
bool CameraPaused()
{
    static DWORD lastPaused;
    if (*reinterpret_cast<const BYTE*>(0x791118) == 1)
    {
        lastPaused = GetTickCount() | 1;
        return true;
    }
    return lastPaused && GetTickCount() - lastPaused < 400;
}

// Commentary hold outside the turn itself: from a match's start and each period's end until
// the turn. Only in a match (not in the menus, where the options must keep their values).
void UpdateCommentaryHold()
{
    static DWORD lastCheck;
    static bool menu = true;
    if (GetTickCount() - lastCheck > 250)
    {
        lastCheck = GetTickCount();
        menu = FrontendMenuVisible();
    }
    if (!menu && GameClock() == 0 && ClockStopped()) g_awaitTurn = true;  // period over
    if (menu && !g_turnStart) g_awaitTurn = true;                          // next match
    HoldCommentary((g_awaitTurn || g_turnStart) && !menu);
}

// The game's sound options (0-100) when a match begins: a player log then shows a muted commentary.
void LogSoundOptionsAtMatchStart()
{
    // once per change of the values (CameraInMatch flickers during a match start)
    static bool inMatch;
    static int lastPbp = -1, lastRink = -1;
    bool now = CameraInMatch();
    if (now && !inMatch && (*SpeechOption[0] != lastPbp || *SpeechOption[1] != lastRink))
    {
        lastPbp = *SpeechOption[0];
        lastRink = *SpeechOption[1];
        Log("sound options: play-by-play %d, rink announcer %d%s", *SpeechOption[0], *SpeechOption[1], g_speechHeld ? " (held for the turn)" : "");
        if (GetEnvironmentVariableA("STEELBLADES_DUMP_OPTIONS", nullptr, 0))
        {
            const BYTE* o = reinterpret_cast<const BYTE*>(0x78D450);
            for (int row = 0; row < 0x180; row += 32)
            {
                char hex[72] = {};
                for (int i = 0; i < 32; i++) sprintf_s(hex + 2 * i, 3, "%02x", o[row + i]);
                Log("options %08x: %s", 0x78D450 + row, hex);
            }
        }
    }
    inMatch = now;
}

void CameraFrame()
{
    g_frames++;
    LogSoundOptionsAtMatchStart();
    if (g_sideCam && !g_testAngleSet) UpdateCommentaryHold();
    FightFrame();
    if (g_sideCam) ShortenPeriodForTest();
    if (!DumpWanted()) return;
    // game state block 0x79BA14..0x79BAFF: log every change (the clock alone once a second)
    {
        static BYTE last[0xEC];
        static DWORD lastClockLog;
        const BYTE* now = reinterpret_cast<const BYTE*>(0x79BA14);
        bool changed = false;
        for (int i = 0; i < 0xEC; i++)
            if (now[i] != last[i] && !(i >= 0x20 && i < 0x22)) changed = true;  // 0x79BA34: clock
        if (changed || GetTickCount() - lastClockLog > 1000)
        {
            char line[1200];
            int n = sprintf_s(line, "camera: state%s clock %d period %d |", changed ? "*" : " ", *reinterpret_cast<const short*>(0x79BA34),
                              *reinterpret_cast<const short*>(0x79BA38));
            for (int i = 0; i < 0xEC && n < 1100; i += 4)
                if (*reinterpret_cast<const DWORD*>(now + i) != *reinterpret_cast<const DWORD*>(last + i) || !changed)
                    n += sprintf_s(line + n, sizeof line - n, " %02x=%08lx", 0x14 + i, *reinterpret_cast<const DWORD*>(now + i));
            Log("%s", line);
            memcpy(last, now, sizeof last);
            lastClockLog = GetTickCount();
        }
    }
    static DWORD last = 0;
    DWORD now = GetTickCount();
    if (now - last < 2000) return;
    last = now;
    for (int v = 0; v < g_viewportCount; v++)
    {
        const float* f = static_cast<const float*>(g_viewports[v]);
        __try
        {
            for (int row = 0x70 / 4; row < 0xB0 / 4; row += 8)
                Log("camera: vp%d +%03x  %.4g %.4g %.4g %.4g  %.4g %.4g %.4g %.4g", v, row * 4, f[row], f[row + 1], f[row + 2],
                    f[row + 3], f[row + 4], f[row + 5], f[row + 6], f[row + 7]);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            Log("camera: vp%d unreadable", v);
        }
    }
}
