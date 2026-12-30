// Steel Blades d3d8.dll: frame statistics and diagnostic frame capture.
//   Every 2 seconds of rendering the log gets frames per second and frame times.
//   STEELBLADES_CAPTURE_FRAMES=<seconds>  save the back buffer every <seconds> to
//                                         steelblades-frame.bmp next to the DLL
#include "d3d8impl.h"
#include <tlhelp32.h>
#include <intrin.h>
#include <algorithm>
#include <vector>

static void LodSurveyPresent();

namespace
{
LARGE_INTEGER g_freq, g_last, g_windowStart;
double g_minMs = 1e9, g_maxMs = 0;
int g_frames;
DWORD g_captureMs, g_lastCapture;
LONGLONG g_windowPrims;  // primitives drawn in the current stats window
LONG g_counts[PerfCounterCount];
LONGLONG g_times[PerfTimerCount];
ULONG64 g_lastCycles, g_cycleSum;
int g_cycleFrames;
LONG g_windowLocks, g_windowNormalFrames;
const char* const kTimerNames[PerfTimerCount] = {"lock", "upload", "present", "draw"};
const char* const kCounterNames[PerfCounterCount] = {"locks", "static-locks", "tex-uploads", "new-tex", "new-buf", "new-shader", "draws", "audio-locks"};

void DescribeCounts(char* out, size_t size)
{
    out[0] = 0;
    for (int i = 0; i < PerfCounterCount; i++)
    {
        char part[40];
        sprintf_s(part, "%s %ld ", kCounterNames[i], g_counts[i]);
        strcat_s(out, size, part);
        g_counts[i] = 0;
    }
    for (int i = 0; i < PerfTimerCount; i++)
    {
        char part[40];
        sprintf_s(part, "%s %.1fms ", kTimerNames[i], g_times[i] * 1000.0 / g_freq.QuadPart);
        strcat_s(out, size, part);
        g_times[i] = 0;
    }
}
char g_framePath[MAX_PATH];

void Capture(IDirect3DDevice9Ex* dev, const char* path = g_framePath)
{
    IDirect3DSurface9 *bb = nullptr, *sys = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    D3DSURFACE_DESC d;
    bb->GetDesc(&d);
    if ((d.Format == D3DFMT_X8R8G8B8 || d.Format == D3DFMT_A8R8G8B8) &&
        SUCCEEDED(dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
        SUCCEEDED(dev->GetRenderTargetData(bb, sys)))
    {
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY)))
        {
            FILE* f = nullptr;
            if (fopen_s(&f, path, "wb") == 0 && f)
            {
                DWORD size = d.Width * d.Height * 4;
                BITMAPFILEHEADER fh = {0x4D42, 54 + size, 0, 0, 54};
                BITMAPINFOHEADER ih = {sizeof ih, (LONG)d.Width, -(LONG)d.Height, 1, 32, BI_RGB, size, 2835, 2835, 0, 0};
                fwrite(&fh, sizeof fh, 1, f);
                fwrite(&ih, sizeof ih, 1, f);
                for (UINT y = 0; y < d.Height; y++) fwrite(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch, d.Width * 4, 1, f);
                fclose(f);
                Log("frame: captured %ux%u", d.Width, d.Height);
            }
            else Log("frame: cannot write %s (errno %d)", path, errno);
            sys->UnlockRect();
        }
    }
    if (sys) sys->Release();
    bb->Release();
}
}  // namespace

void InstallFrameTools(HINSTANCE dll)
{
    QueryPerformanceFrequency(&g_freq);
    g_lodSurvey = GetEnvironmentVariableA("STEELBLADES_LOD", nullptr, 0) != 0;
    char value[16];
    if (!GetEnvironmentVariableA("STEELBLADES_CAPTURE_FRAMES", value, sizeof value)) return;
    g_captureMs = strtoul(value, nullptr, 10) * 1000;
    if (!g_captureMs) g_captureMs = 5000;
    DWORD n = GetModuleFileNameA(dll, g_framePath, MAX_PATH);
    while (n > 0 && g_framePath[n - 1] != '\\') n--;
    g_framePath[n] = 0;
    strcat_s(g_framePath, "steelblades-frame.bmp");
}

// Called right before the frame is presented.
void FrameStatsBeforePresent(IDirect3DDevice9Ex* dev)
{
    LodSurveyPresent();
    // STEELBLADES_CAPTURE_SLOW: for the first stalls of a match, save the frame before the stall
    // and the frame after it (diagnostics: what does the game do while it stops rendering?).
    static int slowMode = -1, pairs = 0;
    static char dir[MAX_PATH];
    if (slowMode < 0)
    {
        slowMode = GetEnvironmentVariableA("STEELBLADES_CAPTURE_SLOW", nullptr, 0) ? 1 : 0;
        GetModuleFileNameA(GetModuleHandleA("d3d8.dll"), dir, MAX_PATH);
        if (char* e = strrchr(dir, '\\')) e[1] = 0;
    }
    if (slowMode && pairs < 4 && g_last.QuadPart)
    {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double ms = (now.QuadPart - g_last.QuadPart) * 1000.0 / g_freq.QuadPart;
        char path[MAX_PATH];
        if (ms > 55 && ms < 120 && g_frames > 30)
        {
            sprintf_s(path, "%sslow%d-after.bmp", dir, pairs);
            Capture(dev, path);
            char from[MAX_PATH];
            sprintf_s(from, "%sslow-prev.bmp", dir);
            sprintf_s(path, "%sslow%d-before.bmp", dir, pairs);
            MoveFileExA(from, path, MOVEFILE_REPLACE_EXISTING);
            Log("frame: stall %.0f ms, saved pair %d", ms, pairs);
            pairs++;
        }
        else
        {
            sprintf_s(path, "%sslow-prev.bmp", dir);
            Capture(dev, path);
        }
    }
    if (g_captureMs && GetTickCount() - g_lastCapture >= g_captureMs)
    {
        g_lastCapture = GetTickCount();
        static int n = 0;
        char path[MAX_PATH];
        sprintf_s(path, "%.*sframe-%03d.bmp", static_cast<int>(strlen(g_framePath) - strlen("steelblades-frame.bmp")), g_framePath, n++);
        Capture(dev, path);
        Log("frame: saved frame-%03d at t=%.1f s", n - 1, GetTickCount() / 1000.0);
    }
}

void StallSamplerOnPresent();
int TakeSimSteps();
namespace
{
LONG g_cameraChanged, g_cameraFrames;
LONG g_stepHist[5];  // frames with 0, 1, 2, 3, 4+ simulation steps in the current window
LONG g_steps;
}

// Called right after the frame was presented.
void FrameStatsAfterPresent()
{
    StallSamplerOnPresent();
    int steps = TakeSimSteps();
    if (steps >= 0)
    {
        g_stepHist[steps > 4 ? 4 : steps]++;
        g_steps += steps;
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (g_last.QuadPart)
    {
        double ms = (now.QuadPart - g_last.QuadPart) * 1000.0 / g_freq.QuadPart;
        if (ms < g_minMs) g_minMs = ms;
        if (ms > g_maxMs) g_maxMs = ms;
        g_frames++;
        // CPU cycles the render thread actually used in this frame, against the running average:
        // a slow frame with ordinary cycles was waiting or not scheduled, not computing.
        ULONG64 cycles = 0;
        QueryThreadCycleTime(GetCurrentThread(), &cycles);
        ULONG64 used = g_lastCycles ? cycles - g_lastCycles : 0;
        g_lastCycles = cycles;
        double avgCycles = g_cycleFrames ? static_cast<double>(g_cycleSum) / g_cycleFrames : 0;
        if (ms > 40)
        {
            char counts[256];
            DescribeCounts(counts, sizeof counts);
            Log("slow frame %.1f ms at t=%.1f s: %s cpu %.2fx of an average frame, sim steps %d", ms, GetTickCount() / 1000.0, counts,
                avgCycles > 0 ? used / avgCycles : 0.0, steps);
        }
        else
        {
            if (used)
            {
                g_cycleSum += used;
                g_cycleFrames++;
            }
            g_windowLocks += g_counts[PerfAudioLock];
            g_windowNormalFrames++;
        }
    }
    else
    {
        g_windowStart = now;
    }
    g_last = now;
    for (auto& c : g_counts) c = 0;  // counters describe a single frame
    for (auto& t : g_times) t = 0;
    double windowMs = (now.QuadPart - g_windowStart.QuadPart) * 1000.0 / g_freq.QuadPart;
    if (windowMs >= 2000 && g_frames > 0)
    {
        Log("frames: %.1f fps, frame time min %.2f / avg %.2f / max %.2f ms, audio locks per normal frame %.1f",
            g_frames * 1000.0 / windowMs, g_minMs, windowMs / g_frames, g_maxMs,
            g_windowNormalFrames ? static_cast<double>(g_windowLocks) / g_windowNormalFrames : 0.0);
        g_windowLocks = g_windowNormalFrames = 0;
        if (GetEnvironmentVariableA("STEELBLADES_LOD", nullptr, 0)) Log("draw: %lld primitives per frame", g_windowPrims / g_frames);
        g_windowPrims = 0;
        if (g_stepHist[0] + g_stepHist[1] + g_stepHist[2] + g_stepHist[3] + g_stepHist[4])
            Log("sim: %.1f steps/s; frames with 0/1/2/3/4+ steps: %ld %ld %ld %ld %ld", g_steps * 1000.0 / windowMs,
                g_stepHist[0], g_stepHist[1], g_stepHist[2], g_stepHist[3], g_stepHist[4]);
        if (g_cameraFrames)
            Log("motion: camera changed in %ld of %ld frames (%.1f distinct pictures/s)", g_cameraChanged, g_cameraFrames,
                g_cameraChanged * 1000.0 / windowMs);
        g_cameraChanged = g_cameraFrames = 0;
        if (GetEnvironmentVariableA("STEELBLADES_LOG_CLOCK", nullptr, 0))
        {
            // nhl2004.exe 1.04: remaining seconds of the period (word at 0x79BA34) and tenths.
            Log("clock: %d s (tenths %d), timer ticks %lu", *reinterpret_cast<volatile short*>(0x79BA34), *reinterpret_cast<volatile short*>(0x79BA36), *reinterpret_cast<volatile DWORD*>(0x7D5CA4));
        }
        {
            // Every 30 s: the game's timer thread (word at 0x7D5CA4, 120 ticks/s) and the match clock
            // (remaining seconds at 0x79BA34) against real time, so a player's log shows a game that
            // runs too fast. Measured: 120 ticks/s, the clock 6 game seconds per second (accelerated).
            static LARGE_INTEGER s_since;
            static DWORD s_ticks;
            static short s_clock;
            static double s_clockRun;
            DWORD ticks = *reinterpret_cast<volatile DWORD*>(0x7D5CA4);
            short clock = *reinterpret_cast<volatile short*>(0x79BA34);
            if (s_clock > clock && s_clock - clock < 200) s_clockRun += s_clock - clock;
            s_clock = clock;
            double sinceS = (now.QuadPart - s_since.QuadPart) / static_cast<double>(g_freq.QuadPart);
            if (!s_since.QuadPart) s_since = now, s_ticks = ticks;
            else if (sinceS >= 30)
            {
                Log("speed: game timer %.1f ticks/s, match clock %.1f game s per s", (ticks - s_ticks) / sinceS, s_clockRun / sinceS);
                s_since = now;
                s_ticks = ticks;
                s_clockRun = 0;
            }
        }
        for (auto& h : g_stepHist) h = 0;
        g_steps = 0;
        g_windowStart = now;
        g_frames = 0;
        g_minMs = 1e9;
        g_maxMs = 0;
    }
}

void FrameCameraSample(bool changed)
{
    g_cameraFrames++;
    if (changed) g_cameraChanged++;
}

// Saves the back buffer as <fileName> next to the DLL.
void CaptureFrameTo(IDirect3DDevice9Ex* dev, const char* fileName)
{
    char path[MAX_PATH];
    GetModuleFileNameA(GetModuleHandleA("d3d8.dll"), path, MAX_PATH);
    if (char* e = strrchr(path, '\\')) e[1] = 0;
    strcat_s(path, fileName);
    Capture(dev, path);
}

void PerfCount(PerfCounter c) { g_counts[c]++; }
void PerfPrimitives(UINT n) { g_windowPrims += n; }

bool g_lodSurvey;
namespace
{
bool g_lodSurveyFrame;
std::vector<std::pair<unsigned long long, int>> g_lodDraws;  // key shader<<40 | vertices<<20 | prims
}
void LodSurveyDraw(DWORD shader, UINT vertices, UINT prims)
{
    if (!g_lodSurveyFrame) return;
    unsigned long long key = (static_cast<unsigned long long>(shader & 0xFFFFFF) << 40) | (static_cast<unsigned long long>(vertices & 0xFFFFF) << 20) | (prims & 0xFFFFF);
    for (auto& d : g_lodDraws)
        if (d.first == key)
        {
            d.second++;
            return;
        }
    g_lodDraws.push_back({key, 1});
}
static void LodSurveyPresent()
{
    static DWORD last;
    if (g_lodSurveyFrame)
    {
        g_lodSurveyFrame = false;
        std::sort(g_lodDraws.begin(), g_lodDraws.end(), [](auto& a, auto& b) { return (a.first & 0xFFFFF) > (b.first & 0xFFFFF); });
        char line[2048];
        int n = 0;
        line[0] = 0;
        for (size_t i = 0; i < g_lodDraws.size() && i < 40; i++)
        {
            auto k = g_lodDraws[i].first;
            n += sprintf_s(line + n, sizeof line - n, " %llx:%llu/%llu x%d", k >> 40, (k >> 20) & 0xFFFFF, k & 0xFFFFF, g_lodDraws[i].second);
            if (n > 1900) break;
        }
        Log("lod: %zu shapes:%s", g_lodDraws.size(), line);
        g_lodDraws.clear();
    }
    if (g_lodSurvey && GetTickCount() - last > 10000)
    {
        last = GetTickCount();
        g_lodSurveyFrame = true;
    }
}
void PerfAddTime(PerfTimer t, LONGLONG ticks) { g_times[t] += ticks; }

// ---------------------------------------------------------------- stall sampler
// STEELBLADES_PROFILE=1: when a frame runs longer than 45 ms, a watchdog thread suspends the
// render thread and logs where it is (instruction pointer plus return addresses found on the
// stack), to find the cause of hitches outside Direct3D.
namespace
{
volatile LONG g_renderThread;
int g_profileMode;
volatile LONGLONG g_lastPresentTicks;

void Describe(DWORD address, char* out, size_t size)
{
    HMODULE m = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(static_cast<UINT_PTR>(address)), &m) && m)
    {
        char name[MAX_PATH];
        GetModuleFileNameA(m, name, MAX_PATH);
        const char* base = strrchr(name, '\\');
        if (m == GetModuleHandleA(nullptr))
            sprintf_s(out, size, "%08lx", address);  // game code: absolute address
        else
            sprintf_s(out, size, "%s+%lx", base ? base + 1 : name, address - static_cast<DWORD>(reinterpret_cast<UINT_PTR>(m)));
    }
    else
    {
        sprintf_s(out, size, "?%08lx", address);
    }
}

bool IsCode(DWORD address)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(reinterpret_cast<void*>(static_cast<UINT_PTR>(address)), &mbi, sizeof mbi)) return false;
    return mbi.State == MEM_COMMIT && (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)) && mbi.Type == MEM_IMAGE;
}

bool SampleThread(DWORD tid, const char* label, double ms, const char* marker = nullptr)
{
    HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, tid);
    if (!t) return false;
    if (SuspendThread(t) == static_cast<DWORD>(-1))
    {
        CloseHandle(t);
        return false;
    }
    CONTEXT ctx = {};
    ctx.ContextFlags = CONTEXT_CONTROL;
    char line[1024] = {};
    if (GetThreadContext(t, &ctx))
    {
        char where[96];
        Describe(ctx.Eip, where, sizeof where);
        sprintf_s(line, "%s %.0f ms [%lu]: at %s, stack:", label, ms, tid, where);
        // Return-address candidates: stack values that point into executable image code.
        const DWORD* sp = reinterpret_cast<const DWORD*>(static_cast<UINT_PTR>(ctx.Esp));
        int found = 0;
        for (int i = 0; i < 2048 && found < 14; i++)
        {
            DWORD v;
            if (!ReadProcessMemory(GetCurrentProcess(), sp + i, &v, sizeof v, nullptr)) break;
            if (!IsCode(v)) continue;
            char part[96];
            Describe(v, part, sizeof part);
            strcat_s(line, " ");
            strcat_s(line, part);
            found++;
        }
    }
    ResumeThread(t);
    CloseHandle(t);
    Log("%s", line);
    return marker && strstr(line, marker);
}

volatile LONG g_uiBeat;    // GetTickCount of the window thread's last timer message
volatile LONG g_uiThread;

DWORD WINAPI StallWatchdog(LPVOID)
{
    LONGLONG sampledFrame = 0;
    for (;;)
    {
        Sleep(5);
        // The window thread (menus) stopped handling its timer for 3 s: sample it, a few times a second.
        if (g_profileMode == 2 && g_uiThread && g_uiBeat && GetTickCount() - static_cast<DWORD>(g_uiBeat) > 3000)
        {
            static int uiSamples;
            if (uiSamples++ < 200) SampleThread(static_cast<DWORD>(g_uiThread), "ui-hang", GetTickCount() - static_cast<DWORD>(g_uiBeat));
            Sleep(250);
            continue;
        }
        LONGLONG last = g_lastPresentTicks;
        if (!last || !g_renderThread || last == sampledFrame) continue;
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double ms = (now.QuadPart - last) * 1000.0 / g_freq.QuadPart;
        if (g_profileMode == 2)
        {
            // Hot-spot mode: sample the render thread every 2 ms while a frame runs long.
            if (ms > 25 && ms < 2000)
            {
                SampleThread(static_cast<DWORD>(g_renderThread), "hot", ms);
                Sleep(2);
            }
            else if (ms >= 2000)
            {
                // A long hang (no frame for seconds): a few samples per second, at most 200.
                static int longSamples;
                if (longSamples++ < 200) SampleThread(static_cast<DWORD>(g_renderThread), "hang", ms);
                Sleep(250);
            }
            continue;
        }
        if (ms > 45 && ms < 2000)
        {
            sampledFrame = last;
            static int detailed = 0;
            {
                auto rd = [](DWORD a) { return *reinterpret_cast<volatile DWORD*>(static_cast<UINT_PTR>(a)); };
                auto rb = [](DWORD a) { return *reinterpret_cast<volatile BYTE*>(static_cast<UINT_PTR>(a)); };
                Log("stall vars %.0f ms: bcf28=%ld bcf20=%u cc7c8=%ld a9504=%u 7990c=%u 79befe=%u",
                    ms, (LONG)rd(0x7BCF28), rb(0x7BCF20), (LONG)rd(0x7CC7C8), rb(0x7A9504), rb(0x77990C), rd(0x79BEFE) & 0xFFFF);
            }
            // 0065819e: the game's audio stream lock (WaitForSingleObject on 0x7D5E98).
            bool waitsForLock = SampleThread(static_cast<DWORD>(g_renderThread), "stall", ms, "0065819e");
            if (waitsForLock && detailed < 3)  // the first few stalls: every thread, to find what the game waits for
            {
                detailed++;
                HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
                THREADENTRY32 te = {sizeof te};
                for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
                    if (te.th32OwnerProcessID == GetCurrentProcessId() && te.th32ThreadID != GetCurrentThreadId() &&
                        te.th32ThreadID != static_cast<DWORD>(g_renderThread))
                        SampleThread(te.th32ThreadID, "  other", ms);
                CloseHandle(snap);
            }
        }
    }
}
}  // namespace

void StallSamplerHeartbeat(DWORD uiThread)
{
    g_uiThread = static_cast<LONG>(uiThread);
    g_uiBeat = static_cast<LONG>(GetTickCount());
}

void InstallStallSampler()
{
    char value[8] = {};
    if (!GetEnvironmentVariableA("STEELBLADES_PROFILE", value, sizeof value)) return;
    g_profileMode = atoi(value);
    CloseHandle(CreateThread(nullptr, 0, StallWatchdog, nullptr, 0, nullptr));
}

namespace
{
// STEELBLADES_PROFILE=6: once, 60 s after the first frame, search writable memory for perspective
// projection matrices (row-major, x scale / y scale = 0.75) and log where they are.
void ScanForProjections()
{
    int found = 0;
    BYTE* p = nullptr;
    MEMORY_BASIC_INFORMATION mbi;
    while (VirtualQuery(p, &mbi, sizeof mbi) && found < 40)
    {
        BYTE* next = static_cast<BYTE*>(mbi.BaseAddress) + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && (mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY)) && !(mbi.Protect & PAGE_GUARD))
        {
            const float* f = static_cast<const float*>(mbi.BaseAddress);
            size_t n = mbi.RegionSize / 4;
            for (size_t i = 0; i + 16 <= n && found < 40; i++)
            {
                float sx = f[i], sy = f[i + 5];
                if (!(sx > 0.3f && sx < 10.f && sy > 0.3f && sy < 10.f)) continue;
                if (f[i + 1] != 0 || f[i + 2] != 0 || f[i + 3] != 0 || f[i + 4] != 0 || f[i + 6] != 0 || f[i + 7] != 0) continue;
                if (f[i + 11] != 1.f && f[i + 11] != -1.f) continue;
                if (f[i + 15] != 0) continue;
                float r = sx / sy;
                if (r < 0.74f || r > 0.76f) continue;
                Log("projection matrix at %p: %.4g %.4g | %.4g %.4g %.4g %.4g", f + i, sx, sy, f[i + 10], f[i + 11], f[i + 14], f[i + 15]);
                found++;
            }
        }
        p = next;
    }
    Log("projection scan: %d found", found);
}
}  // namespace

void StallSamplerOnPresent()
{
    {
        static DWORD first = 0;
        static bool scanned = false;
        if (!first) first = GetTickCount();
        if (!scanned && g_profileMode == 6 && GetTickCount() - first > 60000)
        {
            scanned = true;
            ScanForProjections();
        }
    }
    static int logged = 0;
    static int presents = 0;
    presents++;
    if (g_profileMode && (presents == 3000 || presents == 6000 || presents == 9000) && ++logged)
    {
        // Game return addresses on the stack of a Present call: where the game renders a frame.
        const DWORD* sp = reinterpret_cast<const DWORD*>(_AddressOfReturnAddress());
        char line[1024] = "present called from:";
        for (int i = 0, found = 0; i < 2048 && found < 16; i++)
        {
            DWORD v = sp[i];
            if (v < 0x401000 || v > 0x6F0000 || !IsCode(v)) continue;
            char part[16];
            sprintf_s(part, " %08lx", v);
            strcat_s(line, part);
            found++;
        }
        Log("%s", line);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    g_renderThread = static_cast<LONG>(GetCurrentThreadId());
    g_lastPresentTicks = now.QuadPart;
}
