// Steel Blades shot arrow (Blades of Steel): an arrow moves up and down the goal mouth of the goal
// the puck is in front of; a shot goes where the arrow is when it is released. This holds for
// every shot (players and computer), as in the original: on defence the goalie should be kept in
// line with the arrow.
//
// Puck (0x79CB64 -> puck object): +0x84 position (x across, y height, z along the rink), +0xC0
// owner (index into the player table 0x79CD68, -1 = loose), +0x34 trajectory object:
// +0x1C position, +0x28 previous position, +0x34 velocity per simulation step (= position -
// previous), +0x40 a copy of the velocity. Rink (1/4 inch): goal lines z = +-4176 (0x79BF10),
// half width 2040, goal mouth 6 ft = +-144 across.
//
// The overlay is drawn into the game's frame right before it is presented, with the main game
// viewport's view * projection (viewport+0xB0, as drawn).
// Diagnostics: STEELBLADES_PUCKMARK=1 also marks the puck and both goals; STEELBLADES_ARROWLOG=1
// logs every release of the puck.
#include <windows.h>
#include <d3d9.h>
#include <cmath>
#include "d3d8impl.h"
#include <string>

namespace
{
using Vtx = OverlayVtx;

const float kGoalLine = 4176.0f;
const float kZoneLine = 1300.0f;      // the arrow shows once the puck is past the blue line
const float kSweep = 128.0f;          // arrow travel: +-128 across (posts at +-144)
const DWORD kSweepMs = 1400;          // post to post
const float kMinShotSpeed = 45.0f;    // per simulation step; slower releases are passes or dumps

bool g_on;
bool g_mark;
bool g_log;
D3DCOLOR g_fill = D3DCOLOR_ARGB(255, 225, 28, 28), g_edge = D3DCOLOR_ARGB(220, 20, 20, 20);  // red as in the original
float g_scoreboardAlpha = 1.0f;

// Row-vector convention: clip = (x, y, z, 1) * vp.
bool Project(const float* vp, float x, float y, float z, float w, float h, float* sx, float* sy)
{
    float cx = x * vp[0] + y * vp[4] + z * vp[8] + vp[12];
    float cy = x * vp[1] + y * vp[5] + z * vp[9] + vp[13];
    float cw = x * vp[3] + y * vp[7] + z * vp[11] + vp[15];
    if (cw <= 1.0f) return false;  // behind the camera
    *sx = (cx / cw + 1.0f) * 0.5f * w;
    *sy = (1.0f - cy / cw) * 0.5f * h;
    return true;
}

void Tri(Vtx* v, int& n, float ax, float ay, float bx, float by, float cx, float cy, D3DCOLOR c)
{
    v[n++] = {ax, ay, 0.0f, 1.0f, c};
    v[n++] = {bx, by, 0.0f, 1.0f, c};
    v[n++] = {cx, cy, 0.0f, 1.0f, c};
}

void Diamond(Vtx* v, int& n, float x, float y, float r, D3DCOLOR c)
{
    Tri(v, n, x, y - r, x + r, y, x, y + r, c);
    Tri(v, n, x, y - r, x, y + r, x - r, y, c);
}

// An arrow from (tx, ty) (tip) pointing along (dx, dy) (unit), length len, with an outline.
void Arrow(Vtx* v, int& n, float tx, float ty, float dx, float dy, float len, D3DCOLOR fill, D3DCOLOR edge)
{
    float px = -dy, py = dx;  // perpendicular
    for (int pass = 0; pass < 2; pass++)
    {
        float g = pass == 0 ? len * 0.12f : 0.0f;  // the outline is drawn a little larger, first
        float L = len + 2 * g, head = L * 0.45f, hw = L * 0.32f + g, sw = L * 0.12f + g * 0.5f;
        float ox = tx + dx * g, oy = ty + dy * g;  // tip
        float bx = ox - dx * head, by = oy - dy * head;  // base of the head
        float ex = ox - dx * L, ey = oy - dy * L;        // end of the shaft
        D3DCOLOR c = pass == 0 ? edge : fill;
        Tri(v, n, ox, oy, bx + px * hw, by + py * hw, bx - px * hw, by - py * hw, c);
        Tri(v, n, bx + px * sw, by + py * sw, ex + px * sw, ey + py * sw, ex - px * sw, ey - py * sw, c);
        Tri(v, n, bx + px * sw, by + py * sw, ex - px * sw, ey - py * sw, bx - px * sw, by - py * sw, c);
    }
}

// Across position of the arrow now: a steady sweep from post to post and back.
float ArrowX()
{
    DWORD t = GetTickCount() % (2 * kSweepMs);
    float f = t < kSweepMs ? static_cast<float>(t) / kSweepMs : 2.0f - static_cast<float>(t) / kSweepMs;
    return -kSweep + 2.0f * kSweep * f;
}

// The goal in front of which the arrow shows (+1 / -1), or 0.
int g_side;
int g_follow;  // frames to log the puck after a redirected shot

// Shots. The puck body (puck+0x34) gets its velocity per simulation step from 0x4E7E50
// (SetVelocity, thiscall, const float v[3]); the integrator recomputes it every step, so a shot
// is turned there: from the first velocity after the puck leaves a stick, as long as the puck
// flies on undeflected, every velocity is turned (in the ice plane, keeping speed and rise) by
// the angle between the shot and the line to the arrow.
struct Shot
{
    bool active;
    float c, s;          // rotation (cos, sin) in the x/z plane
    float ox, oz;        // the game's own direction (unit)
    float tx, tz;        // the turned direction (unit)
} g_shot;
int g_hookOwner = -2;
float g_vel[3];
const float kKeepCos = 0.985f;  // about 10 degrees: further off, the puck was deflected

void StartShot(const float* pos, const float* v, float speed)
{
    int side = pos[2] > kZoneLine ? 1 : pos[2] < -kZoneLine ? -1 : 0;
    if (g_log) Log("arrow: release at %.0f %.0f vel %.1f %.1f %.1f speed %.1f side %d", pos[0], pos[2], v[0], v[1], v[2], speed, side);
    if (!side || speed < kMinShotSpeed || side * v[2] < kMinShotSpeed * 0.5f) return;
    float gz = side * kGoalLine;
    // only releases roughly at the goal (within about 45 degrees) are shots; the rest are passes
    float cx = -pos[0], cz = gz - pos[2], cd = sqrtf(cx * cx + cz * cz);
    if (cd < 50.0f || (v[0] * cx + v[2] * cz) / (speed * cd) < 0.7f) return;
    float gx = ArrowX(), dx = gx - pos[0], dz = gz - pos[2], d = sqrtf(dx * dx + dz * dz);
    if (d < 50.0f) return;
    g_shot.ox = v[0] / speed;
    g_shot.oz = v[2] / speed;
    g_shot.tx = dx / d;
    g_shot.tz = dz / d;
    // rotation taking o onto t: cos = o.t, sin = o x t (x/z plane, as x' = x c - z s, z' = x s + z c)
    g_shot.c = g_shot.ox * g_shot.tx + g_shot.oz * g_shot.tz;
    g_shot.s = g_shot.ox * g_shot.tz - g_shot.oz * g_shot.tx;
    g_shot.active = true;
    Log("arrow: shot from %.0f %.0f (speed %.1f) aimed at the arrow %.0f %.0f: turned by %.1f degrees", pos[0], pos[2], speed, gx, gz,
        atan2f(g_shot.s, g_shot.c) * 57.2958f);
    g_follow = g_log ? 40 : 0;
}
}  // namespace

const float* __stdcall ArrowPuckVelocity(BYTE* body, const float* v)
{
    BYTE* puck = *reinterpret_cast<BYTE**>(0x79CB64);
    if (!puck || *reinterpret_cast<BYTE**>(puck + 0x34) != body) return v;
    int owner = *reinterpret_cast<const int*>(puck + 0xC0);
    float speed = sqrtf(v[0] * v[0] + v[2] * v[2]);
    if (owner >= 0 || !ClockRunning())
    {
        g_shot.active = false;
        g_hookOwner = owner;
        return v;
    }
    if (g_hookOwner >= 0)  // the first velocity since the puck left a stick
    {
        g_hookOwner = -1;
        if (speed > 1.0f) StartShot(reinterpret_cast<const float*>(body + 0x1C), v, speed);
    }
    if (!g_shot.active) return v;
    if (speed < 10.0f)
    {
        g_shot.active = false;
        return v;
    }
    float ux = v[0] / speed, uz = v[2] / speed;
    float onTurned = ux * g_shot.tx + uz * g_shot.tz, onOwn = ux * g_shot.ox + uz * g_shot.oz;
    if (onTurned >= kKeepCos && onTurned > onOwn) return v;  // already on the turned course
    if (onOwn < kKeepCos)
    {
        g_shot.active = false;  // deflected (goalie, post, skate, boards): the game's physics again
        if (g_log) Log("arrow:   deflected, velocity %.1f %.1f", v[0], v[2]);
        return v;
    }
    g_vel[0] = v[0] * g_shot.c - v[2] * g_shot.s;
    g_vel[1] = v[1];
    g_vel[2] = v[0] * g_shot.s + v[2] * g_shot.c;
    return g_vel;
}

__declspec(naked) void PuckVelocityHook()
{
    __asm {
        push ecx                    // body (kept)
        push dword ptr [esp + 8]    // velocity
        push ecx
        call ArrowPuckVelocity      // eax = velocity to use
        pop ecx
        mov [esp + 4], eax
        push ecx                    // the replaced instructions
        mov eax, [esp + 8]
        mov edx, 0x4E7E55
        jmp edx
    }
}

namespace
{
}  // namespace

// steelblades.ini next to the DLL, [steelblades]: arrow = red|yellow|green|blue|black,
// scoreboard = opacity of the score board in percent (written by the launcher).
extern "C" IMAGE_DOS_HEADER __ImageBase;

// steelblades.ini next to this DLL.
const char* IniPath()
{
    static char ini[MAX_PATH];
    if (!ini[0])
    {
        DWORD len = GetModuleFileNameA(reinterpret_cast<HMODULE>(&__ImageBase), ini, MAX_PATH);
        while (len > 0 && ini[len - 1] != 0x5C) len--;  // after the last backslash
        ini[len] = 0;
        strcat_s(ini, "steelblades.ini");
    }
    return ini;
}

void ArrowInstall(bool steelBlades)
{
    g_on = steelBlades;
    const char* ini = IniPath();
    char colour[16] = {};
    GetPrivateProfileStringA("steelblades", "arrow", "red", colour, sizeof colour, ini);
    struct Named { const char* name; D3DCOLOR fill, edge; };
    static const Named colours[] = {
        {"red", D3DCOLOR_ARGB(255, 225, 28, 28), D3DCOLOR_ARGB(220, 20, 20, 20)},
        {"yellow", D3DCOLOR_ARGB(255, 255, 214, 40), D3DCOLOR_ARGB(220, 20, 20, 20)},
        {"green", D3DCOLOR_ARGB(255, 40, 200, 70), D3DCOLOR_ARGB(220, 20, 20, 20)},
        {"blue", D3DCOLOR_ARGB(255, 40, 110, 255), D3DCOLOR_ARGB(220, 20, 20, 20)},
        {"black", D3DCOLOR_ARGB(255, 18, 18, 18), D3DCOLOR_ARGB(230, 245, 245, 245)},
    };
    for (const Named& c : colours)
        if (_stricmp(colour, c.name) == 0) g_fill = c.fill, g_edge = c.edge;
    int opacity = GetPrivateProfileIntA("steelblades", "scoreboard", 100, ini);
    g_scoreboardAlpha = steelBlades ? (opacity < 10 ? 10 : opacity > 100 ? 100 : opacity) / 100.0f : 1.0f;
    if (steelBlades) Log("arrow: colour %s, score board opacity %d%%", colour, static_cast<int>(g_scoreboardAlpha * 100 + 0.5f));
    FightInstall(steelBlades, ini);
    g_mark = GetEnvironmentVariableA("STEELBLADES_PUCKMARK", nullptr, 0) != 0;
    g_log = GetEnvironmentVariableA("STEELBLADES_ARROWLOG", nullptr, 0) != 0;
    static const BYTE entry[] = {0x51, 0x8B, 0x44, 0x24, 0x08};
    if (g_on) InstallHook(0x4E7E50, entry, sizeof entry, reinterpret_cast<void*>(&PuckVelocityHook), "shot arrow (shots go to the arrow)");
}

float ScoreboardAlpha() { return g_scoreboardAlpha; }

// Steel Blades rules from the launcher (steelblades.ini [rules]) as a script for the front end's
// top window; reports them back through the document title. Empty outside Steel Blades.
std::wstring SteelBladesRulesScript()
{
    if (!g_on) return L"";
    const char* ini = IniPath();
    auto get = [&](const char* key, int def, int lo, int hi) {
        int v = GetPrivateProfileIntA("rules", key, def, ini);
        return v < lo ? lo : v > hi ? hi : v;
    };
    // only a script variable here: the game's settings object can not be written this early
    // (its setters crash before the game data is loaded). The game setup page
    // (ProfileOverlay.cs, game_setup_interface.js) copies top.SbRules onto oGameData.
    // Tempo ([rules] tempo 0 NHL 2004, 1 arcade, 2 turbo): the game's own gameplay sliders, 0..7
    // (ai_options.html); "NHL 2004" leaves them as they are.
    static const int kTempo[3][5] = {{-1, -1, -1, -1, -1}, {5, 5, 5, 6, 0}, {7, 7, 7, 7, 0}};
    const int* t = kTempo[get("tempo", 1, 0, 2)];
    wchar_t tempo[160] = L"";
    if (t[0] >= 0)
        swprintf_s(tempo, L",GameSpeed:%d,Acceleration:%d,BurstPercent:%d,HitPower:%d,Fatigue:%d", t[0], t[1], t[2], t[3], t[4]);
    wchar_t js[1024];
    swprintf_s(js,
        L"(function(){var t=document.title;window.SbRules={Fighting:%d,SbFightAi:%d,Offsides:%s,Icing:%s,ClockSpeed:%d,Penalties:%d,TieBreak:%d%s};"
        L"var v=[];for(var k in window.SbRules)v.push(k+' '+window.SbRules[k]);document.title='SBRULES:'+v.join(', ');window.sbTitle=t;})();",
        get("fighting", 2, 0, 3), get("fightai", 3, 0, 7), get("offside", 0, 0, 1) ? L"true" : L"false", get("icing", 0, 0, 1) ? L"true" : L"false",
        get("period", 5, 5, 20), get("penalties", 1, 0, 5), get("tiebreak", 1, 0, 5), tempo);
    return js;
}

void OverlayDraw(IDirect3DDevice9Ex* dev)
{
    ScoreClockFrame();
    ScoreClockOverlay(dev);
    FightOverlay(dev);
    if (!g_on) return;
    BYTE* puck = *reinterpret_cast<BYTE**>(0x79CB64);
    const float* vp = CameraMainViewProj();
    if (!puck || !vp) return;
    const float* p = reinterpret_cast<const float*>(puck + 0x84);  // position when last held
    int owner = *reinterpret_cast<const int*>(puck + 0xC0);
    if (const float* t = *reinterpret_cast<float* const*>(puck + 0x34)) p = t + 7;  // live position
    g_side = p[2] > kZoneLine ? 1 : p[2] < -kZoneLine ? -1 : 0;
    if (g_follow > 0 && (--g_follow % 5) == 0)
        if (const float* t = *reinterpret_cast<float* const*>(puck + 0x34))
            Log("arrow:   puck at %.0f %.0f %.0f vel %.1f %.1f owner %d", t[7], t[8], t[9], t[13], t[15], owner);
    // not in the period-start scene, not in stoppages, not in the pause menu
    bool paused = CameraPaused();
    if (g_log)
    {
        static bool wasPaused;
        if (paused != wasPaused) Log("arrow: %s", paused ? "paused, hidden" : "play again");
        wasPaused = paused;
    }
    if (CameraHidesLabels() || !ClockRunning() || paused) return;

    IDirect3DSurface9* rt = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt) return;
    D3DSURFACE_DESC d;
    rt->GetDesc(&d);
    rt->Release();
    float W = static_cast<float>(d.Width), H = static_cast<float>(d.Height);

    Vtx v[96];
    int n = 0;
    float sx, sy;
    if (g_side)
    {
        // tip just in front of the goal line, at puck height above the ice; the arrow points
        // into the goal (its direction on screen from two projected points)
        float z = g_side * (kGoalLine - 70.0f), x = ArrowX();
        float bx, by;
        if (Project(vp, x, 8.0f, z, W, H, &sx, &sy) && Project(vp, x, 8.0f, z - g_side * 60.0f, W, H, &bx, &by))
        {
            float dx = sx - bx, dy = sy - by, l = sqrtf(dx * dx + dy * dy);
            if (l > 0.5f)
            {
                float len = H * 0.045f;
                Arrow(v, n, sx, sy, dx / l, dy / l, len, g_fill, g_edge);
            }
        }
    }
    if (g_mark)
    {
        if (Project(vp, p[0], p[1], p[2], W, H, &sx, &sy)) Diamond(v, n, sx, sy, 10, D3DCOLOR_ARGB(255, 255, 0, 0));
        for (float gz : {-kGoalLine, kGoalLine})
            if (Project(vp, 0.0f, 0.0f, gz, W, H, &sx, &sy)) Diamond(v, n, sx, sy, 8, D3DCOLOR_ARGB(255, 255, 255, 0));
    }
    OverlayTriangles(dev, v, n);
}

namespace
{
IDirect3DStateBlock9* g_overlayState;  // the game's state around the overlays
IDirect3DDevice9Ex* g_overlayStateDev;
}  // namespace

void OverlayDeviceGone(IDirect3DDevice9Ex* dev)
{
    if (!g_overlayState || g_overlayStateDev != dev) return;
    g_overlayState->Release();
    g_overlayState = nullptr;
    g_overlayStateDev = nullptr;
    Log("overlay: state block released with the device");
}

// Draws screen-space triangles (XYZRHW | DIFFUSE) over the finished picture, the game's render
// state saved and restored around it.
namespace
{
void DrawOverlayVerts(IDirect3DDevice9Ex* dev, const void* v, int n, UINT stride, IDirect3DTexture9* tex, bool texColour = false);
}

void OverlayTriangles(IDirect3DDevice9Ex* dev, const OverlayVtx* v, int n) { DrawOverlayVerts(dev, v, n, sizeof(OverlayVtx), nullptr); }

void OverlayTexturedTriangles(IDirect3DDevice9Ex* dev, const OverlayTexVtx* v, int n, IDirect3DTexture9* tex)
{
    DrawOverlayVerts(dev, v, n, sizeof(OverlayTexVtx), tex);
}

void OverlayImageTriangles(IDirect3DDevice9Ex* dev, const OverlayTexVtx* v, int n, IDirect3DTexture9* tex)
{
    DrawOverlayVerts(dev, v, n, sizeof(OverlayTexVtx), tex, true);
}

namespace
{
void DrawOverlayVerts(IDirect3DDevice9Ex* dev, const void* v, int n, UINT stride, IDirect3DTexture9* tex, bool texColour)
{
    if (!n) return;
    IDirect3DSurface9* rt = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt) return;
    D3DSURFACE_DESC d;
    rt->GetDesc(&d);
    rt->Release();

    IDirect3DStateBlock9*& saved = g_overlayState;
    if (saved && g_overlayStateDev != dev) OverlayDeviceGone(g_overlayStateDev);
    if (!saved)
    {
        if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &saved))) return;
        g_overlayStateDev = dev;
    }
    else if (FAILED(saved->Capture()))
        return;
    dev->SetVertexShader(nullptr);
    dev->SetPixelShader(nullptr);
    dev->SetFVF(tex ? D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1 : D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    dev->SetTexture(0, tex);
    dev->SetTexture(1, nullptr);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    // colour from the diffuse (masks), or texture times diffuse (pictures)
    dev->SetTextureStageState(0, D3DTSS_COLOROP, tex && texColour ? D3DTOP_MODULATE : D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, tex && texColour ? D3DTA_TEXTURE : D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    if (tex)  // texture alpha times diffuse alpha, colour from the diffuse
    {
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        dev->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
        dev->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    else
    {
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    }
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    D3DVIEWPORT9 full = {0, 0, d.Width, d.Height, 0.0f, 1.0f};
    dev->SetViewport(&full);
    if (SUCCEEDED(dev->BeginScene()))
    {
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, n / 3, v, stride);
        dev->EndScene();
    }
    saved->Apply();
}
}  // namespace
