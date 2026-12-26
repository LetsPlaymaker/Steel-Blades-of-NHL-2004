// Steel Blades fights (Blades of Steel style) on top of NHL 2004's own fight (newfight.cpp).
//
// NHL 2004: the fight state machine 0x4A0F10 works on the state object [0x79BF38] (byte 0 =
// state, byte 1 = result: 1 time over, 2 fighter 1 lost, 3 fighter 0 lost). State 0 waits
// (0x4A0DE0 at stoppages: both teams' fight meters 0x79BA14/0x79BA18, 0..1000, at least the
// threshold 0x757224[fighting level], the level in bits 23-24 of 0x7A9548), 1-3 set the fight
// up, 4 is the fight itself (0x4A0090 ends it when a fighter's energy drops to 0), 6/7 hand out
// the penalties (0x4A08A0) and 8 cleans up. Fighters 0x79BF30 (team 0, home) / 0x79BF34 (team 1,
// away), 0x34 bytes: +0 player, +0x20 energy (signed byte, 100 at the start), +0x24 action,
// +0x28 command. A command (0x4BA100: 1/2 = punches, 3/4 = stick up/down) starts a move from the
// table 0x7588F0 (current action, animation frame window, command -> move); a punch of command 1
// puts the other fighter in action 8 (or 15), one of command 2 in action 9 (or 16), and in the
// first frames of those, command 3 (high) or 4 (low) blocks it.
//
// Steel Blades (its profile only):
//  - controls: punch button (the game's "command 2" buttons, A/Y on a pad) = punch to the head,
//    with the stick down to the body; block button (B/X) held = block, high or with the stick
//    down low. No grabs from the stick alone.
//  - the computer: its block chance per punch and its attack rate follow [rules] fightai (1..7).
//  - a fight starts at once (no "accept the fight" button for a human team), every skater may
//    fight; "very often" ([rules] fightboost=1) lowers the level-3 threshold to 200 and lets the
//    fight meters grow with the playing time.
//  - after the fight only the loser goes to the box ([rules] fightpenalty 1; 0 = both as in
//    NHL 2004, 2 = nobody).
//  - fight camera ([steelblades] fightcam): "bos" (default) shows the fight like Blades of Steel:
//    a side view across the fighters that turns with them, the home fighter always left
//    (camera.cpp), framed in blue on black, with POWER and a row of red dots per fighter above the
//    frame (home left, away right) and the teams' logos in the upper outer corners; "nhl" keeps NHL 2004's moving fight camera and shows energy
//    bars for both fighters at the top of the picture.
// Diagnostics: STEELBLADES_FIGHTLOG=1 (2 also dumps the fighters), STEELBLADES_FORCEFIGHT=1 fills
// both fight meters so that a fight starts at the next stoppage.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <wincodec.h>
#include <vector>
#include "d3d8impl.h"

#pragma comment(lib, "windowscodecs.lib")

namespace
{
bool g_on, g_force, g_boost;
int g_forceAfter;  // STEELBLADES_FORCEFIGHT=<s>: only after s seconds of running clock
bool g_bosCamera = true;  // [steelblades] fightcam=bos (default) / nhl
int g_log;
int g_ai = 3;       // 1..7
int g_penalty = 1;  // 0 both, 1 loser, 2 nobody
int* const FightThresholds = reinterpret_cast<int*>(0x757224);
const int kBoostThreshold = 200;

BYTE* StateObject() { return *reinterpret_cast<BYTE* const*>(0x79BF38); }
BYTE FightState()
{
    const BYTE* s = StateObject();
    return s ? *s : 0xFF;
}
BYTE* Fighter(int i) { return *reinterpret_cast<BYTE* const*>(0x79BF30 + 4 * i); }
int Energy(const BYTE* f)
{
    int e = static_cast<signed char>(f[0x20]);
    return e < 0 ? 0 : e > 100 ? 100 : e;
}
int Action(const BYTE* f) { return *reinterpret_cast<const int*>(f + 0x24); }

BYTE* FighterOf(const void* player)
{
    for (int i = 0; i < 2; i++)
        if (BYTE* f = Fighter(i))
            if (*reinterpret_cast<void* const*>(f) == player) return f;
    return nullptr;
}

DWORD g_rand = 0x2545F491;
float Random()
{
    g_rand ^= g_rand << 13;
    g_rand ^= g_rand >> 17;
    g_rand ^= g_rand << 5;
    return (g_rand & 0xFFFFFF) / 16777216.0f;
}

// Actions of a fighter who is being punched, and the block that stops the punch.
int BlockFor(int action)
{
    switch (action)
    {
    case 8:
    case 15: return 3;  // high
    case 9:
    case 16: return 4;  // low
    default: return 0;
    }
}

// The game's view of the controller that steers a fighter (its input context, filled before the
// fight input 0x4EAD00 runs): button words (held is active low) and the left stick as an angle
// 0..255 (0 up, 64 right, 128 down).
WORD PadHeld() { return static_cast<WORD>(~*reinterpret_cast<const WORD*>(0x7A1186)); }
WORD PadPressed() { return *reinterpret_cast<const WORD*>(0x7A118A); }
WORD PadMask(DWORD at) { return static_cast<WORD>(*reinterpret_cast<const DWORD*>(at)); }
bool StickDown()
{
    if (!*reinterpret_cast<const int*>(0x7A11A0)) return false;
    int a = *reinterpret_cast<const int*>(0x7A1190) & 255;
    return a >= 88 && a <= 168;
}

int HumanCommand(BYTE* f)
{
    WORD punch = PadMask(0x7A115C) | PadMask(0x7A116C);  // A / Y with the default pad layout
    WORD block = PadMask(0x7A1120) | PadMask(0x7A1160);  // B / X
    bool down = StickDown();
    if (PadPressed() & punch) return down ? 2 : 1;
    if ((PadHeld() & block) && f)
    {
        int want = BlockFor(Action(f));
        if (want && want == (down ? 4 : 3)) return want;
    }
    return 0;
}

// Computer fighters: NHL 2004 decides per frame; on top of that the block is decided once per
// punch and attacks are thinned out (easy) or added (hard).
const float kBlockChance[7] = {0.08f, 0.18f, 0.30f, 0.42f, 0.55f, 0.68f, 0.82f};
const float kAttackKeep[7] = {0.30f, 0.45f, 0.65f, 0.85f, 1.0f, 1.0f, 1.0f};
const float kAttackExtra[7] = {0, 0, 0, 0, 0, 0.006f, 0.014f};

int ComputerCommand(BYTE* f, int command)
{
    if (!f) return command;
    int slot = f == Fighter(0) ? 0 : 1;
    static int lastAction[2] = {-1, -1};
    static bool blocks[2];
    int action = Action(f);
    int level = g_ai < 1 ? 1 : g_ai > 7 ? 7 : g_ai;
    if (action != lastAction[slot])
    {
        lastAction[slot] = action;
        if (BlockFor(action))
        {
            blocks[slot] = Random() < kBlockChance[level - 1];
            if (g_log) Log("fight: computer %s the punch (action %d)", blocks[slot] ? "blocks" : "does not block", action);
        }
    }
    if (int want = BlockFor(action)) return blocks[slot] ? want : 0;
    if (command == 1 || command == 2) return Random() < kAttackKeep[level - 1] ? command : 0;
    if (!command && action == 0 && Random() < kAttackExtra[level - 1]) return Random() < 0.5f ? 1 : 2;
    return command;
}

int __stdcall FightCommand(DWORD from, void* player, int command)
{
    if (!g_on) return command;
    BYTE* f = FighterOf(player);
    bool human = from == 0x4EAE13 || from == 0x4EAE3B;
    int result = human ? HumanCommand(f) : ComputerCommand(f, command);
    if (g_log && (result || command) && (result != command || g_log >= 2))
        Log("fight: %s command %d -> %d (action %d, energy %d)", human ? "human" : "computer", command, result, f ? Action(f) : -1,
            f ? Energy(f) : -1);
    return result;
}

// 0x4BA100 fighter command (cdecl: player, command); entry push esi; mov esi,[esp+8]; push edi.
__declspec(naked) void FightCommandHook()
{
    __asm {
        mov eax, [esp]
        push dword ptr [esp + 8]
        push dword ptr [esp + 8]
        push eax
        call FightCommand
        mov [esp + 8], eax
        push esi
        mov esi, [esp + 8]
        push edi
        push 0x4BA106
        ret
    }
}

// The player object a penalty goes to (0x4BC6E0's first argument) of the fight's loser, or null
// when there is none (both as tired after the time ran out).
const void* LoserPenaltyTarget()
{
    const BYTE* s = StateObject();
    BYTE* f0 = Fighter(0);
    BYTE* f1 = Fighter(1);
    if (!s || !f0 || !f1) return nullptr;
    BYTE* loser = nullptr;
    if (s[1] == 3) loser = f0;
    else if (s[1] == 2) loser = f1;
    else if (Energy(f0) != Energy(f1)) loser = Energy(f0) < Energy(f1) ? f0 : f1;
    if (!loser) return nullptr;
    const BYTE* player = *reinterpret_cast<BYTE* const*>(loser);
    return player ? *reinterpret_cast<void* const*>(player + 4) : nullptr;
}

int __cdecl FightPenalty(void* who, int type, int length)
{
    if (g_penalty == 2 || g_penalty == 1)
    {
        const void* loser = g_penalty == 1 ? LoserPenaltyTarget() : nullptr;
        if (g_penalty == 2 || (loser && who != loser))
        {
            Log("fight: no penalty for the %s (type %d/%d)", g_penalty == 2 ? "fighters" : "winner", type, length);
            return 0;
        }
        Log("fight: penalty for the %s (type %d/%d)", loser ? "loser" : "fighter", type, length);
    }
    return reinterpret_cast<int(__cdecl*)(void*, int, int)>(0x4BC6E0)(who, type, length);
}

bool WriteCode(BYTE* at, const void* bytes, size_t n)
{
    DWORD old;
    if (!VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(at, bytes, n);
    VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
    return true;
}

bool JumpTo(BYTE* at, const BYTE* expect, size_t n, void* target)
{
    if (memcmp(at, expect, n) != 0) return false;
    BYTE code[16];
    code[0] = 0xE9;
    *reinterpret_cast<DWORD*>(code + 1) = static_cast<DWORD>(reinterpret_cast<BYTE*>(target) - at - 5);
    for (size_t i = 5; i < n; i++) code[i] = 0x90;
    return WriteCode(at, code, n);
}

bool RedirectCall(BYTE* at, DWORD expectTarget, void* target)
{
    if (at[0] != 0xE8 || reinterpret_cast<DWORD>(at) + 5 + *reinterpret_cast<DWORD*>(at + 1) != expectTarget) return false;
    DWORD rel = static_cast<DWORD>(reinterpret_cast<BYTE*>(target) - at - 5);
    return WriteCode(at + 1, &rel, 4);
}

// energy bars, shown from the fight's start until a moment after it ended
DWORD g_barsUntil;
int g_shownEnergy[2] = {100, 100};

void Rect(OverlayVtx* v, int& n, float x0, float y0, float x1, float y1, D3DCOLOR c)
{
    OverlayVtx q[4] = {{x0, y0, 0, 1, c}, {x1, y0, 0, 1, c}, {x1, y1, 0, 1, c}, {x0, y1, 0, 1, c}};
    const int idx[6] = {0, 1, 2, 0, 2, 3};
    for (int i : idx) v[n++] = q[i];
}

D3DCOLOR EnergyColour(int e)
{
    if (e > 50) return D3DCOLOR_ARGB(255, 70, 205, 70);
    if (e > 25) return D3DCOLOR_ARGB(255, 240, 196, 40);
    return D3DCOLOR_ARGB(255, 230, 45, 35);
}
}  // namespace

void FightInstall(bool steelBlades, const char* ini)
{
    g_on = steelBlades;
    if (!g_on) return;
    char v[16] = {};
    g_log = GetEnvironmentVariableA("STEELBLADES_FIGHTLOG", v, sizeof v) ? (v[0] >= '2' && v[0] <= '9' ? v[0] - '0' : 1) : 0;
    char forceValue[16] = {};
    g_force = GetEnvironmentVariableA("STEELBLADES_FORCEFIGHT", forceValue, sizeof forceValue) != 0;
    g_forceAfter = atoi(forceValue) > 1 ? atoi(forceValue) : 0;
    char cam[16] = {};
    GetPrivateProfileStringA("steelblades", "fightcam", "bos", cam, sizeof cam, ini);
    g_bosCamera = _stricmp(cam, "nhl") != 0;
    Log("fight: fight camera %s", g_bosCamera ? "Blades of Steel (side view turning with the fighters, home left; frame, POWER, logos)" : "NHL 2004 (energy bars)");
    g_ai = GetPrivateProfileIntA("rules", "fightai", 3, ini);
    g_penalty = GetPrivateProfileIntA("rules", "fightpenalty", 1, ini);
    bool boost = g_boost = GetPrivateProfileIntA("rules", "fightboost", 0, ini) != 0;

    // Every skater may fight: NHL 2004 only picks players with a fighting rating (attribute 13)
    // above 50 (0x4A0271: sub eax, 50 before the "best fighter" pick of 0x4A0210).
    BYTE* limit = reinterpret_cast<BYTE*>(0x4A0273);
    const BYTE zero = 0;
    if (limit[-2] == 0x83 && limit[-1] == 0xE8 && limit[0] == 0x32 && WriteCode(limit, &zero, 1))
        Log("fight: every skater may fight (rating limit 50 -> 0)");

    static const BYTE kCommandEntry[] = {0x56, 0x8B, 0x74, 0x24, 0x08, 0x57};
    if (JumpTo(reinterpret_cast<BYTE*>(0x4BA100), kCommandEntry, sizeof kCommandEntry, FightCommandHook))
        Log("fight: Blades of Steel controls on, computer fighter level %d", g_ai);

    // penalties after the fight (0x4A08A0 per fighter)
    int redirected = 0;
    for (DWORD at : {0x4A0909u, 0x4A092Au, 0x4A0958u, 0x4A097Du, 0x4A099Cu})
        if (RedirectCall(reinterpret_cast<BYTE*>(at), 0x4BC6E0, reinterpret_cast<void*>(FightPenalty))) redirected++;
    Log("fight: penalties after a fight: %s (%d calls)", g_penalty == 0 ? "both fighters" : g_penalty == 1 ? "loser only" : "none",
        redirected);

    if (boost)
    {
        DWORD old;
        if (VirtualProtect(&FightThresholds[3], sizeof(int), PAGE_READWRITE, &old))
        {
            Log("fight: very often: threshold of level 3 %d -> %d", FightThresholds[3], kBoostThreshold);
            FightThresholds[3] = kBoostThreshold;
            VirtualProtect(&FightThresholds[3], sizeof(int), old, &old);
        }
    }
}

// The roster entry of a fighter: the team's on-ice list [[0x79C254 + 4 team] + 4] holds, from
// +8 to +0x20, entries whose first field is the player object (0x4A0210 picks the fighters there).
BYTE* RosterEntry(int team, const BYTE* player)
{
    BYTE* t = *reinterpret_cast<BYTE**>(0x79C254 + 4 * team);
    if (reinterpret_cast<UINT_PTR>(t) < 0x10000 || IsBadReadPtr(t + 4, 4)) return nullptr;
    BYTE* list = *reinterpret_cast<BYTE**>(t + 4);
    if (reinterpret_cast<UINT_PTR>(list) < 0x10000 || IsBadReadPtr(list, 0x24)) return nullptr;
    for (int o = 8; o < 0x24; o += 4)
    {
        BYTE* e = *reinterpret_cast<BYTE**>(list + o);
        if (reinterpret_cast<UINT_PTR>(e) >= 0x10000 && !IsBadReadPtr(e, 0x100) && *reinterpret_cast<BYTE**>(e) == player) return e;
    }
    return nullptr;
}

namespace
{
void ReadCard(int i);
void ForgetCards();
}  // namespace

void FightFrame()
{
    if (!g_on) return;
    BYTE state = FightState();
    static BYTE last = 0xFE;
    if (state != last)
    {
        if (g_log)
        {
            const int* meters = reinterpret_cast<const int*>(0x79BA14);
            BYTE* f0 = Fighter(0);
            BYTE* f1 = Fighter(1);
            const BYTE* s = StateObject();
            Log("fight: state %d -> %d (meters %d %d, level %lu, result %d, energy %d %d)", last, state, meters[0], meters[1],
                (*reinterpret_cast<const DWORD*>(0x7A9548) >> 23) & 3, s ? s[1] : -1, f0 ? Energy(f0) : -1, f1 ? Energy(f1) : -1);
        }
        last = state;
        if (state >= 1 && state <= 3) g_shownEnergy[0] = g_shownEnergy[1] = 100;  // a new fight
        if (state == 0) ForgetCards();
    }
    // Blades of Steel: the fight starts at once. NHL 2004 makes a human team accept it with its
    // "activate fight" button: a team is ready when its entry in 0x79BA1C/0x79BA20 holds a time
    // (> 0); the computer's team is ready as soon as the pair is found. The other team follows.
    if (state == 0)
    {
        int* ready = reinterpret_cast<int*>(0x79BA1C);
        if ((ready[0] > 0) != (ready[1] > 0))
        {
            int t = ready[0] > 0 ? ready[0] : ready[1];
            ready[0] = ready[1] = t;
            if (g_log) Log("fight: accepted for the human team");
        }
    }
    // test: STEELBLADES_FIGHTPAUSE=1 presses the AUTOKEY key (Esc) 3 s into the first fight and
    // again 3 s later (pause menu on and off)
    static DWORD fightStart;
    static int pauseTests;
    if (state == 4 && !fightStart) fightStart = GetTickCount();
    if (fightStart && pauseTests < 2 && GetEnvironmentVariableA("STEELBLADES_FIGHTPAUSE", nullptr, 0) &&
        GetTickCount() - fightStart > 3000u * (pauseTests + 1))
    {
        pauseTests++;
        Log("fight: test presses the pause key (%d)", pauseTests);
        AutoKeyPressNow();
    }
    if (g_bosCamera && state >= 1 && state <= 4)
        for (int i = 0; i < 2; i++) ReadCard(i);
    if (state >= 4 && state <= 6)
    {
        g_barsUntil = GetTickCount() + 2500;
        for (int i = 0; i < 2; i++)
            if (BYTE* f = Fighter(i)) g_shownEnergy[i] = Energy(f);
        // the knock-out: the loser has nothing left even if his last energy was not 0 yet
        const BYTE* s = StateObject();
        if (state >= 5 && s && (s[1] == 2 || s[1] == 3)) g_shownEnergy[s[1] == 2 ? 1 : 0] = 0;
    }
    if (g_log >= 2 && state >= 2 && state <= 6)
    {
        static DWORD next;
        DWORD now = GetTickCount();
        if (now >= next)
        {
            next = now + 250;
            for (int i = 0; i < 2; i++)
            {
                const BYTE* p = Fighter(i);
                if (!p) continue;
                char line[400];
                int len = sprintf_s(line, "fight: f%d", i);
                for (int k = 0; k < 0x34; k += 4) len += sprintf_s(line + len, sizeof line - len, " %08lx", *reinterpret_cast<const DWORD*>(p + k));
                Log("%s", line);
            }
        }
    }
    // "very often": the fight meters also grow with the playing time (6 a second, against the
    // game's own decay of about 70 every 30 s; threshold 200): about one fight a period
    if (g_boost && state == 0 && ClockRunning() && !CameraPaused() && CameraInMatch())
    {
        static DWORD lastGrow;
        DWORD now = GetTickCount();
        if (now - lastGrow >= 1000)
        {
            int* meters = reinterpret_cast<int*>(0x79BA14);
            if (now - lastGrow < 3000)
                for (int i = 0; i < 2; i++) meters[i] = meters[i] + 6 > 1000 ? 1000 : (meters[i] < 0 ? 0 : meters[i]) + 6;
            lastGrow = now;
        }
    }
    if (g_log && state == 0)
    {
        static DWORD lastMeterLog;
        if (GetTickCount() - lastMeterLog > 10000)
        {
            lastMeterLog = GetTickCount();
            const int* meters = reinterpret_cast<const int*>(0x79BA14);
            Log("fight: meters %d %d (clock %s)", meters[0], meters[1], ClockRunning() ? "runs" : "stopped");
        }
    }
    static int runningSeconds;
    {
        static DWORD lastRun;
        if (ClockRunning() && CameraInMatch() && GetTickCount() - lastRun >= 1000)
        {
            lastRun = GetTickCount();
            runningSeconds++;
        }
    }
    if (g_force && state == 0 && CameraInMatch() && runningSeconds >= g_forceAfter)
    {
        int* meters = reinterpret_cast<int*>(0x79BA14);
        meters[0] = meters[1] = 1000;
    }
}

// Blades of Steel fight camera: from the set-up (state 2) to the knock-out (state 5).
bool FightCameraActive()
{
    if (!g_on || !g_bosCamera) return false;
    BYTE state = FightState();
    return state >= 2 && state <= 5 && Fighter(0) && Fighter(1);
}

// Candidate positions of the two fighters (x across, y height, z along the rink). The player
// object keeps its live position at +0x29C for some players and at +0x26C for others (two object
// layouts; goalies have a third one and get neither); both are offered, camera.cpp picks the pair
// that matches the game's fight camera.
bool FightPositionCandidates(float pairs[2][2][3], bool valid[2])
{
    static const int kOffsets[2] = {0x29C, 0x26C};
    const BYTE* p[2];
    valid[0] = valid[1] = false;
    for (int i = 0; i < 2; i++)
    {
        const BYTE* f = Fighter(i);
        p[i] = f ? *reinterpret_cast<BYTE* const*>(f) : nullptr;
        if (reinterpret_cast<UINT_PTR>(p[i]) < 0x10000) return false;
    }
    if (g_log >= 3)
    {
        static DWORD last;
        if (GetTickCount() - last > 400)
        {
            last = GetTickCount();
            const float* a0 = reinterpret_cast<const float*>(p[0] + 0x29C);
            const float* a1 = reinterpret_cast<const float*>(p[1] + 0x29C);
            const float* b0 = reinterpret_cast<const float*>(p[0] + 0x26C);
            const float* b1 = reinterpret_cast<const float*>(p[1] + 0x26C);
            Log("fight: state %d pos 29C %.0f %.0f %.0f / %.0f %.0f %.0f | 26C %.0f %.0f %.0f / %.0f %.0f %.0f", FightState(), a0[0], a0[1], a0[2], a1[0],
                a1[1], a1[2], b0[0], b0[1], b0[2], b1[0], b1[1], b1[2]);
        }
    }
    for (int c = 0; c < 2; c++)
    {
        bool ok = true, nearOrigin = true;
        for (int i = 0; i < 2; i++)
        {
            memcpy(pairs[c][i], p[i] + kOffsets[c], 3 * sizeof(float));
            const float* v = pairs[c][i];
            if (!(fabsf(v[0]) < 2200.0f && fabsf(v[2]) < 4600.0f && v[1] > -10.0f && v[1] < 60.0f)) ok = false;
            if (fabsf(v[0]) > 40.0f || fabsf(v[2]) > 40.0f) nearOrigin = false;  // other layout: small unrelated values
        }
        float dx = pairs[c][0][0] - pairs[c][1][0], dz = pairs[c][0][2] - pairs[c][1][2];
        valid[c] = ok && !nearOrigin && dx * dx + dz * dz < 450.0f * 450.0f;
    }
    return valid[0] || valid[1];
}

// ---- team logos (fe/nhl/images2/logos/logoNN.gif, 123x97 cards on white) ----------------------
namespace
{
struct Logo
{
    std::vector<DWORD> pixels;  // A8R8G8B8
    int w = 0, h = 0;
    IDirect3DTexture9* tex = nullptr;
    IDirect3DDevice9Ex* dev = nullptr;
    void Release()
    {
        if (tex) tex->Release();
        tex = nullptr;
        dev = nullptr;
    }
};
Logo g_logos[2];  // 0 home, 1 away

// The fighters' cards beside the picture: portrait, number and name, fighting rating.
struct Card
{
    const void* player = nullptr;  // whose card it is
    int jersey = -1, fighting = -1, face = -1;
    char name[16] = {};
    Logo photo;
};
Card g_cards[2];  // 0 home, 1 away
CRITICAL_SECTION g_logoLock;
bool g_logoLockReady;

// The card's cut corners are white: white connected to the picture's edge becomes transparent.
void ClearOuterWhite(std::vector<DWORD>& px, int w, int h)
{
    auto white = [&](int i) {
        DWORD c = px[i];
        return ((c >> 16) & 255) > 228 && ((c >> 8) & 255) > 228 && (c & 255) > 228 && (c >> 24);
    };
    std::vector<int> todo;
    for (int x = 0; x < w; x++) todo.push_back(x), todo.push_back((h - 1) * w + x);
    for (int y = 0; y < h; y++) todo.push_back(y * w), todo.push_back(y * w + w - 1);
    while (!todo.empty())
    {
        int i = todo.back();
        todo.pop_back();
        if (!white(i)) continue;
        px[i] = 0;
        int x = i % w, y = i / w;
        if (x > 0) todo.push_back(i - 1);
        if (x < w - 1) todo.push_back(i + 1);
        if (y > 0) todo.push_back(i - w);
        if (y < h - 1) todo.push_back(i + w);
    }
}

bool DecodeLogo(const wchar_t* path, Logo& out, bool clearWhite = true)
{
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return false;
    bool ok = false;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    UINT w = 0, h = 0;
    if (SUCCEEDED(factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(conv->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 1024 && h <= 1024)
    {
        out.pixels.assign(static_cast<size_t>(w) * h, 0);
        if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, w * h * 4, reinterpret_cast<BYTE*>(out.pixels.data()))))
        {
            out.w = static_cast<int>(w);
            out.h = static_cast<int>(h);
            if (clearWhite) ClearOuterWhite(out.pixels, out.w, out.h);
            ok = true;
        }
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    factory->Release();
    return ok;
}

IDirect3DTexture9* LogoTexture(IDirect3DDevice9Ex* dev, Logo& l)
{
    if (l.tex && l.dev == dev) return l.tex;
    l.Release();
    if (!l.w) return nullptr;
    IDirect3DTexture9* t = nullptr;
    if (FAILED(dev->CreateTexture(l.w, l.h, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t, nullptr))) return nullptr;
    D3DLOCKED_RECT r;
    if (FAILED(t->LockRect(0, &r, nullptr, D3DLOCK_DISCARD)))
    {
        t->Release();
        return nullptr;
    }
    for (int y = 0; y < l.h; y++) memcpy(static_cast<BYTE*>(r.pBits) + y * r.Pitch, &l.pixels[static_cast<size_t>(y) * l.w], l.w * 4);
    t->UnlockRect(0);
    l.tex = t;
    l.dev = dev;
    return t;
}

void LogoQuad(OverlayTexVtx* v, int& n, float x0, float y0, float x1, float y1, D3DCOLOR c)
{
    x0 -= 0.5f, y0 -= 0.5f, x1 -= 0.5f, y1 -= 0.5f;
    const OverlayTexVtx a = {x0, y0, 0, 1, c, 0, 0}, b = {x1, y0, 0, 1, c, 1, 0}, d = {x0, y1, 0, 1, c, 0, 1}, e = {x1, y1, 0, 1, c, 1, 1};
    v[n++] = a, v[n++] = b, v[n++] = d;
    v[n++] = b, v[n++] = e, v[n++] = d;
}

// The logos in the upper outer corners of the screen, in the black above the frame: the home
// team's left (its fighter stands left), the away team's right.
// The POWER row (dots included) reaches from dotsLeft to W - dotsLeft: the logos stay outside it.
void DrawLogos(IDirect3DDevice9Ex* dev, float W, float H, float bandBottom, float dotsLeft)
{
    if (!g_logoLockReady) return;
    EnterCriticalSection(&g_logoLock);
    for (int side = 0; side < 2; side++)
    {
        Logo& l = g_logos[side];
        IDirect3DTexture9* t = LogoTexture(dev, l);
        if (!t) continue;
        float margin = H * 0.022f;
        float h = bandBottom - 2 * margin;
        float w = h * l.w / l.h;
        float room = dotsLeft - margin * 2.5f;  // 1.5 margins at the edge, one to the dots
        if (w > room)
        {
            w = room > 0 ? room : 0;
            h = w * l.h / l.w;
        }
        if (w < 8) continue;
        float x0 = side == 0 ? margin * 1.5f : W - margin * 1.5f - w;
        x0 = floorf(x0);
        float y0 = floorf(margin);
        OverlayTexVtx v[6];
        int n = 0;
        LogoQuad(v, n, x0, y0, x0 + floorf(w), y0 + floorf(h), D3DCOLOR_ARGB(255, 255, 255, 255));
        OverlayImageTriangles(dev, v, n, t);
    }
    LeaveCriticalSection(&g_logoLock);
}

std::wstring GameFolder()
{
    wchar_t path[MAX_PATH];
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&GameFolder), &self);
    DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    while (n > 0 && path[n - 1] != L'\\') n--;
    path[n] = 0;
    return path;
}
std::wstring LogoFolder() { return GameFolder() + L"fe\\nhl\\images2\\logos\\"; }

bool Readable(const void* p, size_t n) { return reinterpret_cast<UINT_PTR>(p) >= 0x10000 && !IsBadReadPtr(p, n); }

// A fighter's card from the game's data: the player object's roster record ([player + 0xC]:
// +0x14 number, +0x18 name in capitals, +0x34 picture number in fe/nhl/images2/faces/med) and
// the fighting rating, attribute 13 of the on-ice entry whose first field is the player object
// (the game's own reader 0x4B9660 takes it from +0x8D + 13).
void ReadCard(int i)
{
    Card& c = g_cards[i];
    BYTE* f = Fighter(i);
    BYTE* pl = f && Readable(f, 4) ? *reinterpret_cast<BYTE**>(f) : nullptr;
    if (!Readable(pl, 0x10) || pl == c.player) return;
    const BYTE* rec = *reinterpret_cast<BYTE* const*>(pl + 0xC);
    if (!Readable(rec, 0x38)) return;
    Card fresh;
    fresh.player = pl;
    fresh.jersey = *reinterpret_cast<const int*>(rec + 0x14);
    fresh.face = *reinterpret_cast<const int*>(rec + 0x34);
    for (int k = 0; k < 15; k++)
    {
        char ch = static_cast<char>(rec[0x18 + k]);
        if (!ch) break;
        bool ok = (ch >= 'A' && ch <= 'Z') || ch == ' ' || ch == '-' || ch == '\'' || ch == '.';
        fresh.name[k] = ok ? ch : ' ';
    }
    if (fresh.jersey < 0 || fresh.jersey > 99) fresh.jersey = -1;
    const BYTE* e = RosterEntry(i, pl);
    if (!e)
    {
        const BYTE* q = *reinterpret_cast<BYTE* const*>(pl + 4);
        if (Readable(q, 0xA0) && *reinterpret_cast<BYTE* const*>(q) == pl) e = q;
    }
    if (e) fresh.fighting = e[0x8D + 13];
    if (fresh.face >= 0 && fresh.face <= 9999)
    {
        wchar_t file[64];
        std::wstring dir = GameFolder() + L"fe\\nhl\\images2\\faces\\med\\";
        swprintf_s(file, L"%04d.jpg", fresh.face);
        if (!DecodeLogo((dir + file).c_str(), fresh.photo, false) && !DecodeLogo((dir + L"NHL\\" + file).c_str(), fresh.photo, false))
            DecodeLogo((dir + L"9999.jpg").c_str(), fresh.photo, false);
    }
    if (!g_logoLockReady)
    {
        InitializeCriticalSection(&g_logoLock);
        g_logoLockReady = true;
    }
    EnterCriticalSection(&g_logoLock);
    c.photo.Release();
    c.player = fresh.player;
    c.jersey = fresh.jersey;
    c.fighting = fresh.fighting;
    c.face = fresh.face;
    memcpy(c.name, fresh.name, sizeof c.name);
    c.photo.pixels.swap(fresh.photo.pixels);
    c.photo.w = fresh.photo.w;
    c.photo.h = fresh.photo.h;
    LeaveCriticalSection(&g_logoLock);
    Log("fight: %s fighter #%d %s, fighting %d, picture %04d (%dx%d)", i ? "away" : "home", c.jersey, c.name, c.fighting, c.face, c.photo.w,
        c.photo.h);
}

void ForgetCards()
{
    if (!g_logoLockReady) return;
    EnterCriticalSection(&g_logoLock);
    for (Card& c : g_cards) c.player = nullptr;
    LeaveCriticalSection(&g_logoLock);
}

bool SafeLogoName(const wchar_t* name)
{
    size_t len = name ? wcslen(name) : 0;
    if (len < 5 || len > 40 || _wcsicmp(name + len - 4, L".gif") != 0) return false;
    for (size_t i = 0; i < len - 4; i++)
        if (!iswalnum(name[i]) && name[i] != L'_') return false;
    return true;
}
}  // namespace

bool FightWantsTeams() { return g_on && g_bosCamera; }

// The fight state (0 none, 1..3 set-up and intro, 4 fight, 5 knock-out, 6..8 after).
int FightStateNow() { return g_on ? FightState() : 0; }

void FightSetTeams(const wchar_t* homeLogo, const wchar_t* awayLogo, const wchar_t* homeName, const wchar_t* awayName)
{
    if (!FightWantsTeams()) return;
    if (!g_logoLockReady)
    {
        InitializeCriticalSection(&g_logoLock);
        g_logoLockReady = true;
    }
    const wchar_t* files[2] = {homeLogo, awayLogo};
    Logo fresh[2];
    std::wstring folder = LogoFolder();
    for (int i = 0; i < 2; i++)
    {
        if (!SafeLogoName(files[i]))
        {
            if (files[i] && files[i][0]) Log("fight: %s logo \"%ls\" not usable", i ? "away" : "home", files[i] ? files[i] : L"");
            continue;
        }
        if (!DecodeLogo((folder + files[i]).c_str(), fresh[i])) Log("fight: %s logo %ls could not be read", i ? "away" : "home", files[i]);
    }
    EnterCriticalSection(&g_logoLock);
    for (int i = 0; i < 2; i++)
    {
        g_logos[i].Release();
        g_logos[i].pixels.swap(fresh[i].pixels);
        g_logos[i].w = fresh[i].w;
        g_logos[i].h = fresh[i].h;
    }
    LeaveCriticalSection(&g_logoLock);
    Log("fight: teams: home %ls (%ls, %dx%d), away %ls (%ls, %dx%d)", homeName ? homeName : L"?", homeLogo ? homeLogo : L"-", g_logos[0].w,
        g_logos[0].h, awayName ? awayName : L"?", awayLogo ? awayLogo : L"-", g_logos[1].w, g_logos[1].h);
}

void FightDeviceGone(IDirect3DDevice9Ex* dev)
{
    if (!g_logoLockReady) return;
    EnterCriticalSection(&g_logoLock);
    for (Logo& l : g_logos)
        if (l.dev == dev) l.Release();
    for (Card& c : g_cards)
        if (c.photo.dev == dev) c.photo.Release();
    LeaveCriticalSection(&g_logoLock);
}

namespace
{
// 5x7 pixel letters (bit 4 = left column) and the 7x7 dot of the POWER display
const BYTE kLetters[5][7] = {
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},  // P
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // O
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11},  // W
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},  // E
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},  // R
};
const BYTE kFight[6][7] = {
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},  // F
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},  // I
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},  // G
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},  // H
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},  // T
    {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04},  // !
};
// 5x7 capitals, digits and a few signs for the cards
const BYTE* Glyph(char ch)
{
    static const BYTE az[26][7] = {
        {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},
        {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
        {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
        {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
        {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}, {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
        {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
        {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}, {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
        {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}};
    static const BYTE digits[10][7] = {
        {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
        {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}, {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
        {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
        {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}};
    static const BYTE dash[7] = {0, 0, 0, 0x0E, 0, 0, 0}, dot[7] = {0, 0, 0, 0, 0, 0x0C, 0x0C}, quote[7] = {0x04, 0x04, 0x08, 0, 0, 0, 0},
                      hash[7] = {0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A}, blank[7] = {};
    if (ch >= 'A' && ch <= 'Z') return az[ch - 'A'];
    if (ch >= '0' && ch <= '9') return digits[ch - '0'];
    if (ch == '-') return dash;
    if (ch == '.') return dot;
    if (ch == '\'') return quote;
    if (ch == '#') return hash;
    return blank;
}

const BYTE kDot[7] = {0x1C, 0x3E, 0x7F, 0x7F, 0x7F, 0x3E, 0x1C};
const int kDotsPerFighter = 5;  // 20 energy each

// one row of a pixel picture as runs of rectangles
void PixelRow(OverlayVtx* v, int& n, BYTE bits, int width, float x, float y, float px, D3DCOLOR c)
{
    for (int col = 0; col < width;)
    {
        if (!(bits & (1 << (width - 1 - col))))
        {
            col++;
            continue;
        }
        int end = col;
        while (end < width && (bits & (1 << (width - 1 - end)))) end++;
        Rect(v, n, x + col * px, y, x + end * px, y + px, c);
        col = end;
    }
}

void PowerDot(OverlayVtx* v, int& n, float x, float y, float px)
{
    for (int row = 0; row < 7; row++) PixelRow(v, n, kDot[row], 7, x, y + row * px, px, D3DCOLOR_ARGB(255, 216, 40, 0));
    Rect(v, n, x + 2 * px, y + px, x + 4 * px, y + 2 * px, D3DCOLOR_ARGB(255, 255, 160, 120));  // shine
    Rect(v, n, x + 1 * px, y + 2 * px, x + 2 * px, y + 3 * px, D3DCOLOR_ARGB(255, 255, 160, 120));
}

// a line of pixel text with a dark shadow, left edge x
void PixelText(OverlayVtx* v, int& n, const char* text, float x, float y, float px, D3DCOLOR c)
{
    for (int l = 0; text[l]; l++)
    {
        const BYTE* g = Glyph(text[l]);
        for (int row = 0; row < 7; row++)
        {
            PixelRow(v, n, g[row], 5, x + l * 6 * px + px * 0.5f, y + row * px + px * 0.5f, px, D3DCOLOR_ARGB(255, 50, 0, 0));
            PixelRow(v, n, g[row], 5, x + l * 6 * px, y + row * px, px, c);
        }
    }
}

// The fighters' cards in the black beside the picture, each on its fighter's side: the
// portrait in a blue frame, below it number and name, below that the fighting rating.
// The text goes into v (drawn with the frame), the portraits are drawn afterwards.
struct CardPlace
{
    float x0, y0, x1, y1;
    bool on;
};
void CardTexts(OverlayVtx* v, int& n, float W, float H, float frameLeft, float frameTop, float frameBottom, CardPlace place[2])
{
    if (!g_logoLockReady) return;
    EnterCriticalSection(&g_logoLock);
    float band = frameLeft;  // width of the black beside the frame
    for (int side = 0; side < 2; side++)
    {
        place[side].on = false;
        Card& c = g_cards[side];
        if (!c.player || !c.photo.w) continue;
        char line1[24], line2[24];
        if (c.jersey >= 0) sprintf_s(line1, "%d %s", c.jersey, c.name);
        else sprintf_s(line1, "%s", c.name);
        if (c.fighting >= 0) sprintf_s(line2, "FIGHTING %d", c.fighting);
        else line2[0] = 0;
        int chars = static_cast<int>(strlen(line1) > strlen(line2) ? strlen(line1) : strlen(line2));
        float px = H * 0.0052f;
        if (chars > 0 && chars * 6 * px > band * 0.86f) px = band * 0.86f / (chars * 6);
        px = floorf(px * 2) * 0.5f;
        if (px < 1) px = 1;
        float picH = (frameBottom - frameTop) * 0.46f, picW = picH * c.photo.w / c.photo.h;
        if (picW > band * 0.62f) picW = band * 0.62f, picH = picW * c.photo.h / c.photo.w;
        if (picW < 24) continue;
        float cx = side == 0 ? band * 0.5f : W - band * 0.5f;
        float top = frameTop + (frameBottom - frameTop) * 0.10f;
        float bx0 = floorf(cx - picW * 0.5f), by0 = floorf(top);
        float bx1 = bx0 + floorf(picW), by1 = by0 + floorf(picH);
        float border = H * 0.0045f + 1.0f;
        const D3DCOLOR blue = D3DCOLOR_ARGB(255, 32, 56, 236);
        Rect(v, n, bx0 - border, by0 - border, bx1 + border, by0, blue);
        Rect(v, n, bx0 - border, by1, bx1 + border, by1 + border, blue);
        Rect(v, n, bx0 - border, by0, bx0, by1, blue);
        Rect(v, n, bx1, by0, bx1 + border, by1, blue);
        place[side] = {bx0, by0, bx1, by1, true};
        float ty = by1 + border + H * 0.03f;
        float w1 = (strlen(line1) * 6 - 1) * px;
        PixelText(v, n, line1, floorf(cx - w1 * 0.5f), floorf(ty), px, D3DCOLOR_ARGB(255, 255, 255, 255));
        if (line2[0])
        {
            float w2 = (strlen(line2) * 6 - 1) * px;
            PixelText(v, n, line2, floorf(cx - w2 * 0.5f), floorf(ty + 7 * px + H * 0.018f), px, D3DCOLOR_ARGB(255, 236, 88, 56));
        }
    }
    LeaveCriticalSection(&g_logoLock);
}

void CardPhotos(IDirect3DDevice9Ex* dev, const CardPlace place[2])
{
    if (!g_logoLockReady) return;
    EnterCriticalSection(&g_logoLock);
    for (int side = 0; side < 2; side++)
    {
        if (!place[side].on) continue;
        IDirect3DTexture9* t = LogoTexture(dev, g_cards[side].photo);
        if (!t) continue;
        OverlayTexVtx q[6];
        int k = 0;
        LogoQuad(q, k, place[side].x0, place[side].y0, place[side].x1, place[side].y1, D3DCOLOR_ARGB(255, 255, 255, 255));
        OverlayImageTriangles(dev, q, k, t);
    }
    LeaveCriticalSection(&g_logoLock);
}

// The fight in Blades of Steel style: black around a blue-framed picture, POWER above it with
// each fighter's energy as red dots on his side of the word (the camera keeps the home fighter
// left), and the teams' logos in the upper corners.
void BladesOfSteelFrame(IDirect3DDevice9Ex* dev, float W, float H)
{
    static OverlayVtx v[6 * 2400];
    int n = 0;
    float boxH = H * 0.70f, boxW = boxH * 1.30f;
    if (boxW > W * 0.92f) boxW = W * 0.92f;
    float x0 = (W - boxW) * 0.5f, x1 = x0 + boxW, y0 = H * 0.19f, y1 = y0 + boxH;
    float border = H * 0.0085f + 1.0f;
    const D3DCOLOR black = D3DCOLOR_ARGB(255, 0, 0, 0), blue = D3DCOLOR_ARGB(255, 32, 56, 236);
    Rect(v, n, 0, 0, W, y0, black);
    Rect(v, n, 0, y1, W, H, black);
    Rect(v, n, 0, y0, x0, y1, black);
    Rect(v, n, x1, y0, W, y1, black);
    Rect(v, n, x0 - border, y0 - border, x1 + border, y0, blue);
    Rect(v, n, x0 - border, y1, x1 + border, y1 + border, blue);
    Rect(v, n, x0 - border, y0, x0, y1, blue);
    Rect(v, n, x1, y0, x1 + border, y1, blue);
    // The game's intro (state 1..3: the fighters skate together, close-ups) is not shown: its
    // position fields hold only the fighters' places for the fight, not where they are now. The
    // picture stays black with a pulsing FIGHT! until the fight itself starts (state 4), when the
    // camera cuts straight to the fighters. Also black while the camera has not found them.
    float fa[3], fb[3];
    BYTE st = FightState();
    if (st < 4 || !CameraFightFighters(fa, fb))
    {
        Rect(v, n, x0, y0, x1, y1, black);
        if (st < 4)
        {
            float big = H * 0.022f;
            float fw = (6 * 6 - 1) * big, fx = (W - fw) * 0.5f, fy = (y0 + y1) * 0.5f - 3.5f * big;
            float t = static_cast<float>(GetTickCount() % 900) / 900.0f;
            int glow = static_cast<int>(140 + 115 * (0.5f + 0.5f * cosf(t * 6.2831853f)));
            for (int l = 0; l < 6; l++)
                for (int row = 0; row < 7; row++)
                {
                    PixelRow(v, n, kFight[l][row], 5, fx + l * 6 * big + big * 0.6f, fy + row * big + big * 0.6f, big, D3DCOLOR_ARGB(255, 60, 0, 0));
                    PixelRow(v, n, kFight[l][row], 5, fx + l * 6 * big, fy + row * big, big, D3DCOLOR_ARGB(255, 255, glow * 88 / 255, glow * 56 / 255));
                }
        }
    }

    // POWER, centred above the frame
    float px = H * 0.0085f;
    float textW = (5 * 6 - 1) * px, tx = (W - textW) * 0.5f, ty = y0 - border - H * 0.035f - 7 * px;
    for (int l = 0; l < 5; l++)
        for (int row = 0; row < 7; row++)
        {
            PixelRow(v, n, kLetters[l][row], 5, tx + l * 6 * px + px * 0.5f, ty + row * px + px * 0.5f, px, D3DCOLOR_ARGB(255, 60, 0, 0));
            PixelRow(v, n, kLetters[l][row], 5, tx + l * 6 * px, ty + row * px, px, D3DCOLOR_ARGB(255, 236, 88, 56));
        }
    const int left = 0;  // home fighter (team 0) left, the camera turns to keep him there
    float dotStep = 8.5f * px, gap = 2.5f * px;
    for (int side = 0; side < 2; side++)
    {
        int e = g_shownEnergy[side == 0 ? left : 1 - left];
        int dots = e <= 0 ? 0 : (e * kDotsPerFighter + 99) / 100;
        for (int d = 0; d < dots; d++)
        {
            // the dots grow away from the word
            float x = side == 0 ? tx - gap - 7 * px - d * dotStep : tx + textW + gap + d * dotStep;
            PowerDot(v, n, x, ty, px);
        }
    }
    CardPlace cards[2];
    CardTexts(v, n, W, H, x0 - border, y0, y1, cards);
    OverlayTriangles(dev, v, n);
    DrawLogos(dev, W, H, y0 - border, tx - gap - 7 * px - (kDotsPerFighter - 1) * dotStep);
    CardPhotos(dev, cards);
}
}  // namespace

void FightOverlay(IDirect3DDevice9Ex* dev)
{
    if (!g_on) return;
    bool frame = FightCameraActive();
    if (!frame && (!g_barsUntil || GetTickCount() > g_barsUntil)) return;
    bool paused = CameraPaused();
    if (g_log)
    {
        static bool wasPaused;
        if (paused != wasPaused) Log("fight: %s", paused ? "paused, energy bars hidden" : "energy bars shown again");
        wasPaused = paused;
    }
    if (paused) return;
    IDirect3DSurface9* rt = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt) return;
    D3DSURFACE_DESC d;
    rt->GetDesc(&d);
    rt->Release();
    float W = static_cast<float>(d.Width), H = static_cast<float>(d.Height);
    if (g_bosCamera)
    {
        if (frame) BladesOfSteelFrame(dev, W, H);
        return;
    }
    // away fighter (team 1) on the left, home fighter on the right, as on the game's own fight
    // display; each bar empties towards its own screen edge
    OverlayVtx v[6 * 12];
    int n = 0;
    float barW = W * 0.30f, barH = H * 0.03f, top = H * 0.06f, margin = W * 0.04f, edge = H * 0.004f + 1.0f;
    for (int side = 0; side < 2; side++)
    {
        int e = g_shownEnergy[side == 0 ? 1 : 0];
        float x0 = side == 0 ? margin : W - margin - barW, x1 = x0 + barW;
        Rect(v, n, x0 - edge, top - edge, x1 + edge, top + barH + edge, D3DCOLOR_ARGB(235, 245, 245, 245));
        Rect(v, n, x0, top, x1, top + barH, D3DCOLOR_ARGB(225, 15, 15, 20));
        float fill = barW * e / 100.0f;
        if (fill > 0)
        {
            if (side == 0) Rect(v, n, x0, top, x0 + fill, top + barH, EnergyColour(e));
            else Rect(v, n, x1 - fill, top, x1, top + barH, EnergyColour(e));
        }
    }
    OverlayTriangles(dev, v, n);
}
