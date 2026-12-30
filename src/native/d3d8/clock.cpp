// Score clock designs (launcher: NHL 2004 / NHL 2005 / NHL 06 / NHL 07, steelblades.ini
// [display] clock = nhl04 | nhl05 | nhl06 | nhl07).
//
// NHL 2004's score clock is the FEng package Clock.fng (ugi\overlay.viv). Its object [0x7BD8A0]
// (made by 0x58F530) holds the package (+0xDC) and its elements (looked up by 0x58EEF0):
// +0x9C TEXT, +0xA0 TIME, +0xA4 PERIOD, +0xA8 AWAY TEAM, +0xAC AWAY SCORE, +0xB0 HOME TEAM,
// +0xB4 HOME SCORE, +0xB8 PP, +0xBC POWER PLAY, +0xC0 PP TEXT, +0xC4..+0xD8 faceoff/call parts.
// [0x7BD8A4] = 1 while the clock is shown: the game shows it at stoppages and hides it in play
// (0x58F2A0 shows it and clears bit 0x02 of [package+0x14]; that bit set hides the package).
// An element: +0x1C flags (0x400000 = changed), +0x54 the running script (+0x30 its name hash:
// h = -1, h = h*33 + upper(c); "SHOW", "HIDE", "INIT"), +0x60 its text (UTF-16 pointer).
//
// Another design: NHL 2004's package stays hidden, and the design's pictures made by the import
// from the player's discs (SteelBlades.Core ScoreboardImport: game folder
// steelblades\scoreboard\<design>\layout.txt, board.png, pp.png, msg.png, fontN.png) are drawn
// with the texts of NHL 2004's elements, whenever NHL 2004 would show its own clock (fading in
// and out), in the 4:3 area where NHL 2004 draws its HUD. The power play panel follows POWER PLAY,
// the message line TEXT.
//
// Diagnostics: STEELBLADES_CLOCKLOG=1 logs NHL 2004's clock elements every 2 s;
// STEELBLADES_CLOCK=<design> overrides the setting; STEELBLADES_CLOCKDEMO=1 shows both panels with sample texts.
#include <windows.h>
#include <wincodec.h>
#include <stdio.h>
#include <math.h>
#include <string>
#include <vector>
#include <algorithm>
#include "d3d8impl.h"

namespace
{
int g_log = -1;
bool g_custom;       // a design other than NHL 2004's is set up
bool g_loaded;       // its files were read
std::string g_design = "nhl04";
float g_shown;       // 0..1, fades with NHL 2004's "shown"
DWORD g_lastTick;

bool Readable(const void* p, size_t n) { return reinterpret_cast<UINT_PTR>(p) >= 0x10000 && !IsBadReadPtr(p, n); }

BYTE* ClockObject()
{
    BYTE* o = *reinterpret_cast<BYTE* const*>(0x7BD8A0);
    return Readable(o, 0xE0) ? o : nullptr;
}

BYTE* Element(BYTE* o, int offset)
{
    BYTE* el = *reinterpret_cast<BYTE* const*>(o + offset);
    return Readable(el, 0x64) ? el : nullptr;
}

DWORD Hash(const char* s)
{
    DWORD h = 0xFFFFFFFF;
    for (; *s; s++) h = h * 33 + static_cast<BYTE>(*s >= 'a' && *s <= 'z' ? *s - 32 : *s);
    return h;
}

DWORD ScriptOf(BYTE* el)
{
    BYTE* script = el ? *reinterpret_cast<BYTE* const*>(el + 0x54) : nullptr;
    return Readable(script, 0x34) ? *reinterpret_cast<const DWORD*>(script + 0x30) : 0;
}

bool Hidden(BYTE* el)
{
    static const DWORD hide = Hash("HIDE");
    return !el || ScriptOf(el) == hide;
}

std::string Text(BYTE* el)
{
    std::string s;
    const wchar_t* w = el && Readable(el + 0x60, 4) ? *reinterpret_cast<const wchar_t* const*>(el + 0x60) : nullptr;
    if (!Readable(w, 2)) return s;
    for (int i = 0; i < 63 && Readable(w + i, 2) && w[i]; i++) s += w[i] < 256 ? static_cast<char>(w[i]) : '?';
    return s;
}

std::wstring Folder()
{
    wchar_t path[MAX_PATH];
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&Folder), &self);
    DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    while (n > 0 && path[n - 1] != L'\\') n--;
    path[n] = 0;
    return path;
}

// ---------------------------------------------------------------- the design's files

struct Picture
{
    std::vector<DWORD> px;  // BGRA
    int w = 0, h = 0;
    IDirect3DTexture9* tex = nullptr;
    IDirect3DDevice9Ex* dev = nullptr;
    int shrink = 0;  // halvings of the uploaded copy
    void Release()
    {
        if (tex) tex->Release();
        tex = nullptr;
        dev = nullptr;
    }
};

struct GlyphInfo
{
    int x, y, w, h, left, top, adv;
    bool present;
};

struct Font
{
    Picture pic;
    GlyphInfo glyphs[256] = {};
};

struct Layer
{
    std::string name;
    Picture pic;
    bool hasPicture = false;
    float x = 0, y = 0;
};

struct Field
{
    std::string role, layer;
    int font = 0, align = 0;
    float x = 0, y = 0, w = 0, scale = 1;
    DWORD argb = 0xFFFFFFFF;
};

int g_k = 4;
bool g_upper;
std::vector<Font> g_fonts;
std::vector<Layer> g_layers;
std::vector<Field> g_fields;

bool Decode(const std::wstring& path, Picture& out)
{
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return false;
    bool ok = false;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    UINT w = 0, h = 0;
    if (SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(conv->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 4096 && h <= 4096)
    {
        out.px.assign(static_cast<size_t>(w) * h, 0);
        if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, w * h * 4, reinterpret_cast<BYTE*>(out.px.data()))))
        {
            out.w = static_cast<int>(w);
            out.h = static_cast<int>(h);
            ok = true;
        }
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    factory->Release();
    return ok;
}

bool Load()
{
    std::wstring dir = Folder() + L"steelblades\\scoreboard\\" + std::wstring(g_design.begin(), g_design.end()) + L"\\";
    FILE* f = nullptr;
    if (_wfopen_s(&f, (dir + L"layout.txt").c_str(), L"r") || !f)
    {
        Log("clock: %s not imported (no layout.txt), NHL 2004's clock stays", g_design.c_str());
        return false;
    }
    char line[512];
    bool ok = true;
    while (ok && fgets(line, sizeof line, f))
    {
        char a[64] = {}, b[64] = {}, c[64] = {};
        int i = 0, code = 0;
        if (sscanf_s(line, "scale %d", &g_k) == 1) continue;
        if (sscanf_s(line, "upper %d", &i) == 1) { g_upper = i != 0; continue; }
        if (sscanf_s(line, "font %d %63s", &i, a, static_cast<unsigned>(sizeof a)) == 2)
        {
            if (i != static_cast<int>(g_fonts.size())) { ok = false; break; }
            g_fonts.emplace_back();
            std::string file(a);
            ok = Decode(dir + std::wstring(file.begin(), file.end()), g_fonts.back().pic);
            continue;
        }
        GlyphInfo g = {};
        if (sscanf_s(line, "glyph %d %d %d %d %d %d %d %d %d", &i, &code, &g.x, &g.y, &g.w, &g.h, &g.left, &g.top, &g.adv) == 9)
        {
            if (i >= 0 && i < static_cast<int>(g_fonts.size()) && code >= 0 && code < 256)
            {
                g.present = true;
                g_fonts[i].glyphs[code] = g;
            }
            continue;
        }
        Layer l;
        if (sscanf_s(line, "layer %63s %63s %f %f", a, static_cast<unsigned>(sizeof a), b, static_cast<unsigned>(sizeof b), &l.x, &l.y) == 4)
        {
            l.name = a;
            std::string file(b);
            l.hasPicture = file != "-" && Decode(dir + std::wstring(file.begin(), file.end()), l.pic);
            g_layers.push_back(l);
            continue;
        }
        Field fd;
        unsigned argb = 0;
        if (sscanf_s(line, "field %63s %63s %d %f %f %f %d %x %f", a, static_cast<unsigned>(sizeof a), c, static_cast<unsigned>(sizeof c), &fd.font,
                     &fd.x, &fd.y, &fd.w, &fd.align, &argb, &fd.scale) == 9)
        {
            fd.role = a;
            fd.layer = c;
            fd.argb = argb;
            if (fd.font >= 0 && fd.font < static_cast<int>(g_fonts.size())) g_fields.push_back(fd);
        }
    }
    fclose(f);
    if (!ok || g_layers.empty())
    {
        Log("clock: %s: layout or pictures unreadable, NHL 2004's clock stays", g_design.c_str());
        g_fonts.clear();
        g_layers.clear();
        g_fields.clear();
        return false;
    }
    // a panel's time before its text (the text starts behind the time)
    std::stable_partition(g_fields.begin(), g_fields.end(), [](const Field& f) { return f.role != "pptext"; });
    Log("clock: design %s, %zu layers, %zu fields, %zu fonts", g_design.c_str(), g_layers.size(), g_fields.size(), g_fonts.size());
    return true;
}

// The picture as a texture, halved while it would be drawn at less than half its size (no mipmaps).
IDirect3DTexture9* Texture(IDirect3DDevice9Ex* dev, Picture& p, float drawScale)
{
    int shrink = 0;
    while (drawScale * (1 << shrink) < 0.5f && shrink < 3 && (p.w >> (shrink + 1)) > 0 && (p.h >> (shrink + 1)) > 0) shrink++;
    if (p.tex && p.dev == dev && p.shrink == shrink) return p.tex;
    p.Release();
    if (!p.w) return nullptr;
    int w = p.w >> shrink, h = p.h >> shrink, n = 1 << shrink;
    IDirect3DTexture9* t = nullptr;
    if (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t, nullptr))) return nullptr;
    D3DLOCKED_RECT r;
    if (FAILED(t->LockRect(0, &r, nullptr, D3DLOCK_DISCARD)))
    {
        t->Release();
        return nullptr;
    }
    for (int y = 0; y < h; y++)
    {
        DWORD* row = reinterpret_cast<DWORD*>(static_cast<BYTE*>(r.pBits) + y * r.Pitch);
        for (int x = 0; x < w; x++)
        {
            if (n == 1)
            {
                row[x] = p.px[static_cast<size_t>(y) * p.w + x];
                continue;
            }
            // box filter, colour weighted by alpha
            unsigned sa = 0, sr = 0, sg = 0, sb = 0;
            for (int dy = 0; dy < n; dy++)
                for (int dx = 0; dx < n; dx++)
                {
                    DWORD c = p.px[static_cast<size_t>(y * n + dy) * p.w + x * n + dx];
                    unsigned a = c >> 24;
                    sa += a;
                    sr += ((c >> 16) & 255) * a;
                    sg += ((c >> 8) & 255) * a;
                    sb += (c & 255) * a;
                }
            unsigned a = sa / (n * n);
            row[x] = sa ? (a << 24) | ((sr / sa) << 16) | ((sg / sa) << 8) | (sb / sa) : 0;
        }
    }
    t->UnlockRect(0);
    p.tex = t;
    p.dev = dev;
    p.shrink = shrink;
    return t;
}

void Quad(OverlayTexVtx* v, int& n, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, D3DCOLOR c)
{
    x0 -= 0.5f, y0 -= 0.5f, x1 -= 0.5f, y1 -= 0.5f;
    const OverlayTexVtx a = {x0, y0, 0, 1, c, u0, v0}, b = {x1, y0, 0, 1, c, u1, v0}, d = {x0, y1, 0, 1, c, u0, v1}, e = {x1, y1, 0, 1, c, u1, v1};
    v[n++] = a, v[n++] = b, v[n++] = d;
    v[n++] = b, v[n++] = e, v[n++] = d;
}

D3DCOLOR Faded(DWORD argb, float alpha)
{
    unsigned a = static_cast<unsigned>((argb >> 24) * alpha + 0.5f);
    return (a > 255 ? 255u << 24 : a << 24) | (argb & 0xFFFFFF);
}

// Text width in movie units.
float Width(const Field& fd, const std::string& s)
{
    float w = 0;
    for (unsigned char ch : s)
        if (g_fonts[fd.font].glyphs[ch].present) w += g_fonts[fd.font].glyphs[ch].adv * fd.scale;
    return w;
}

// The texts of the fields shown (role -> text).
struct Texts
{
    std::string get[12];
    static int Index(const std::string& role)
    {
        static const char* roles[] = {"away", "awayscore", "home", "homescore", "time", "period", "msg", "pptime", "pptext", "ppteam"};
        for (int i = 0; i < 10; i++)
            if (role == roles[i]) return i;
        return -1;
    }
};

void DrawText(IDirect3DDevice9Ex* dev, const Field& fd, std::string s, float ox, float oy, float m, float alpha, float minX, float maxX)
{
    if (s.empty()) return;
    if (g_upper)
        for (char& ch : s) ch = static_cast<char>(toupper(static_cast<unsigned char>(ch)));
    Font& font = g_fonts[fd.font];
    float drawScale = fd.scale * m;
    IDirect3DTexture9* t = Texture(dev, font.pic, drawScale);
    if (!t) return;
    float tw = static_cast<float>(font.pic.w), th = static_cast<float>(font.pic.h);
    float width = Width(fd, s);
    float pen = fd.x + (fd.align == 1 ? fd.w - width : fd.align == 2 ? (fd.w - width) / 2 : 0);
    if (pen + width > maxX) pen = maxX - width;  // stays inside the picture
    if (pen < minX) pen = minX;
    std::vector<OverlayTexVtx> v(s.size() * 6);
    int n = 0;
    D3DCOLOR c = Faded(fd.argb, alpha);
    for (unsigned char ch : s)
    {
        const GlyphInfo& g = font.glyphs[ch];
        if (!g.present) continue;
        if (g.w && g.h)
        {
            float x0 = ox + (pen + g.left * fd.scale) * m, y0 = oy + (fd.y + g.top * fd.scale) * m;
            Quad(v.data(), n, x0, y0, x0 + g.w * drawScale, y0 + g.h * drawScale, g.x / tw, g.y / th, (g.x + g.w) / tw, (g.y + g.h) / th, c);
        }
        pen += g.adv * fd.scale;
    }
    OverlayImageTriangles(dev, v.data(), n, t);
}

void ReleaseAll()
{
    for (Font& f : g_fonts) f.pic.Release();
    for (Layer& l : g_layers) l.pic.Release();
}
}  // namespace

void ScoreClockInstall()
{
    std::wstring ini = Folder() + L"steelblades.ini";
    wchar_t wide[16] = {};
    GetPrivateProfileStringW(L"display", L"clock", L"nhl04", wide, 16, ini.c_str());
    char design[16] = {};
    for (int i = 0; i < 15 && wide[i]; i++) design[i] = static_cast<char>(wide[i]);
    char env[16] = {};
    if (GetEnvironmentVariableA("STEELBLADES_CLOCK", env, sizeof env)) strcpy_s(design, env);
    g_design = design;
    g_custom = g_design == "nhl05" || g_design == "nhl06" || g_design == "nhl07";
    if (g_custom) Log("clock: design %s chosen", g_design.c_str());
}

void ScoreClockFrame()
{
    if (g_log < 0) g_log = GetEnvironmentVariableA("STEELBLADES_CLOCKLOG", nullptr, 0) ? 1 : 0;
    BYTE* o = ClockObject();
    if (!o) return;
    bool shown = *reinterpret_cast<const BYTE*>(0x7BD8A4) != 0;
    if (g_custom && !g_loaded)
    {
        g_loaded = true;
        g_custom = Load();
    }
    BYTE* pkg = *reinterpret_cast<BYTE* const*>(o + 0xDC);
    if (g_custom && Readable(pkg, 0x18)) pkg[0x14] |= 0x02;  // NHL 2004's clock stays hidden
    if (!g_log) return;
    static DWORD last;
    DWORD now = GetTickCount();
    if (now - last < 2000) return;
    last = now;
    Log("clock: obj %p shown %d pkg %p flags %02x", o, shown, pkg, Readable(pkg, 0x18) ? pkg[0x14] : 0xFF);
    static const char* names[] = {"TEXT", "TIME", "PERIOD", "AWAY TEAM", "AWAY SCORE", "HOME TEAM", "HOME SCORE", "PP", "POWER PLAY", "PP TEXT",
                                  "+C4", "+C8", "+CC", "+D0", "+D4", "+D8"};
    for (int i = 0; i < 16; i++)
    {
        BYTE* el = Element(o, 0x9C + 4 * i);
        if (!el) continue;
        DWORD h = ScriptOf(el);
        const char* script = h == Hash("SHOW") ? "SHOW" : h == Hash("HIDE") ? "HIDE" : h == Hash("INIT") ? "INIT" : "?";
        Log("clock:   %-10s flags %08lx script %08lx %-4s text \"%s\"", names[i], *reinterpret_cast<const DWORD*>(el + 0x1C), h, script, Text(el).c_str());
    }
}

void ScoreClockOverlay(IDirect3DDevice9Ex* dev)
{
    if (!g_custom || !g_loaded) return;
    BYTE* o = ClockObject();
    DWORD now = GetTickCount();
    float dt = g_lastTick ? (now - g_lastTick) / 1000.0f : 0.0f;
    g_lastTick = now;
    bool want = o && *reinterpret_cast<const BYTE*>(0x7BD8A4) != 0 && !CameraPaused() && !FightCameraActive();
    g_shown += (want ? 1 : -1) * dt / 0.25f;  // a quarter second in or out
    g_shown = g_shown < 0 ? 0 : g_shown > 1 ? 1 : g_shown;
    if (g_shown <= 0 || !o) return;
    float alpha = g_shown * ScoreboardAlpha();

    IDirect3DSurface9* rt = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt) return;
    D3DSURFACE_DESC d;
    rt->GetDesc(&d);
    rt->Release();
    // the movie's 640×480 in the 4:3 area NHL 2004 draws its HUD in (centred on a wide picture)
    float m = d.Height / 480.0f;
    float ox = (d.Width - 640.0f * m) / 2, oy = 0;
    if (ox < 0) m = d.Width / 640.0f, ox = 0, oy = (d.Height - 480.0f * m) / 2;
    // Placement on the whole picture (player feedback 28.12.2026): NHL 2005's and NHL 06's boards sit at
    // the picture's left edge (with their own margin), not at the edge of the centred 4:3 area. NHL 07's
    // bar spans the picture's width with its contents (teams, score, time, period, the arrow: 43..392 of 640) centred.
    bool bar = g_design == "nhl07";
    if (bar)
        ox += (320.0f - 217.0f) * m;
    else
        ox = 0;
    float maxX = (d.Width - ox) / m - 4;  // right edge of the picture in movie units

    // the texts from NHL 2004's elements
    std::string texts[10];
    texts[0] = Text(Element(o, 0xA8));
    texts[1] = Text(Element(o, 0xAC));
    texts[2] = Text(Element(o, 0xB0));
    texts[3] = Text(Element(o, 0xB4));
    texts[4] = Text(Element(o, 0xA0));
    texts[5] = Text(Element(o, 0xA4));
    BYTE* message = Element(o, 0x9C);
    bool showMsg = !Hidden(message) && !Text(message).empty();
    if (showMsg) texts[6] = Text(message);
    // A power play: the teams' skaters on the ice differ ([[0x79C254]+0xD6], [[0x79C258]+0xD6],
    // as NHL 2004's own clock reads them, 0x58CAF0). Its time: the last word of POWER PLAY's text.
    int skaters[2] = {};
    for (int t = 0; t < 2; t++)
    {
        const BYTE* team = *reinterpret_cast<const BYTE* const*>(0x79C254 + 4 * t);
        skaters[t] = Readable(team, 0xD8) ? team[0xD6] : 0;
    }
    bool showPp = skaters[0] >= 3 && skaters[1] >= 3 && skaters[0] <= 6 && skaters[1] <= 6 && skaters[0] != skaters[1];
    if (showPp)
    {
        std::string s = Text(Element(o, 0xBC));
        size_t sp = s.find_last_of(' ');
        std::string time = sp == std::string::npos ? s : s.substr(sp + 1);
        texts[7] = time.find(':') != std::string::npos ? time : "";
        int hi = skaters[0] > skaters[1] ? skaters[0] : skaters[1], lo = skaters[0] + skaters[1] - hi;
        char line[16];
        sprintf_s(line, "%d ON %d", hi, lo);
        texts[8] = line;
    }

    static int demo = -1;  // STEELBLADES_CLOCKDEMO=1: both panels with sample texts (test pictures)
    if (demo < 0) demo = GetEnvironmentVariableA("STEELBLADES_CLOCKDEMO", nullptr, 0) ? 1 : 0;
    if (demo)
    {
        showMsg = showPp = true;
        texts[6] = "ICING";
        texts[7] = "1:23";
        texts[8] = "5 ON 4";
    }
    for (Layer& l : g_layers)
    {
        if ((l.name == "msg" && !showMsg) || (l.name == "pp" && !showPp)) continue;
        if (l.hasPicture)
        {
            float scale = m / g_k;
            if (IDirect3DTexture9* t = Texture(dev, l.pic, scale))
            {
                OverlayTexVtx v[6];
                int n = 0;
                float x0 = floorf(ox + l.x * m), y0 = floorf(oy + l.y * m);
                float x1 = x0 + l.pic.w * scale, y1 = y0 + l.pic.h * scale;
                D3DCOLOR c = Faded(0xFFFFFFFF, alpha);
                Quad(v, n, x0, y0, x1, y1, 0, 0, 1, 1, c);
                OverlayImageTriangles(dev, v, n, t);
                if (bar && l.name == "board")
                {
                    // the bar's plain ends drawn on to the picture's edges
                    n = 0;
                    float px = 1.0f / l.pic.w;
                    if (x0 > 0) Quad(v, n, 0, y0, x0, y1, 2 * px, 0, 6 * px, 1, c);
                    if (n) OverlayImageTriangles(dev, v, n, t);
                    n = 0;
                    if (x1 < d.Width) Quad(v, n, x1, y0, static_cast<float>(d.Width), y1, 1 - 6 * px, 0, 1 - 2 * px, 1, c);
                    if (n) OverlayImageTriangles(dev, v, n, t);
                }
            }
        }
        // the panel's time first: the text after it starts behind it
        float afterTime = -1e9f;
        for (const Field& fd : g_fields)
        {
            if (fd.layer != l.name) continue;
            int i = Texts::Index(fd.role);
            if (i < 0 || i >= 10) continue;
            float minX = fd.role == "pptext" ? afterTime : -1e9f;
            DrawText(dev, fd, texts[i], ox, oy, m, alpha, minX, maxX);
            if (fd.role == "pptime")
            {
                float w = Width(fd, texts[i]);
                float right = fd.x + (fd.align == 1 ? fd.w : fd.align == 2 ? (fd.w + w) / 2 : w);
                const GlyphInfo& space = g_fonts[fd.font].glyphs[' '];
                afterTime = right + (space.present ? space.adv * fd.scale : 3.0f);
            }
        }
    }
}

void ScoreClockDeviceGone(IDirect3DDevice9Ex*) { ReleaseAll(); }
