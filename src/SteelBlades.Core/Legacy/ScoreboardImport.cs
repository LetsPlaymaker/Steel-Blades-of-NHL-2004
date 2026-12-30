using System.Buffers.Binary;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;
using SteelBlades.Core.Archives;
using SteelBlades.Core.Imaging;
using SteelBlades.Core.Sources;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// The score clocks of NHL 2005, NHL 06 and NHL 07, drawn from the player's discs for d3d8.dll
/// (clock.cpp), which shows the one picked in the launcher in place of NHL 2004's.
///
/// Each game has its clock as an EA APT movie (Flash-like): fe\gameapt.viv → ScoreClockAptSetVar.big
/// (.apt, .const, .ebo geometry, .fsh textures), with shared parts imported from NHLInGameLib.big.
/// Characters: Shape (an .ebo geometry named "id-1"; each submesh a textured or gouraud quad),
/// EditText, Sprite (frames of PlaceObject: depth, character, 2×2 matrix, translation, colour
/// multiply and add). Text: NHL 2005/06 draw EA bitmap fonts (fe\*.ffn, picked by realfont.txt),
/// NHL 07 the TrueType font in gameapt.viv's fonts.big.
///
/// Written per design (game folder steelblades\scoreboard\nhl05|nhl06|nhl07): board.png (the clock
/// without its texts), pp.png (the power play panel), msg.png (the message line), the fonts as
/// pictures and layout.txt (where the pictures and text fields go, in the movie's 640×480 units).
/// </summary>
public static class ScoreboardImport
{
    public const string GameDir = @"steelblades\scoreboard";
    private const int K = 4;  // pictures at 4× the movie's size: sharp up to 4K

    /// <summary>A design: its disc, the text fields by role (EditText ids) and the sprites of the panels shown only at times.</summary>
    private sealed record Design(string Id, string Name, SourceKind Disc, Dictionary<int, string> Fields, int MsgSprite, int PpSprite,
                                 (float Pt, string File)[] BitmapFonts, bool Upper, float TextDy, float PpTimeDx = 0);

    private static readonly Design[] Designs =
    [
        new("nhl05", "NHL 2005", SourceKind.Nhl05Disc2,
            new() { [18] = "away", [17] = "awayscore", [19] = "home", [20] = "homescore", [14] = "time", [21] = "period", [3] = "msg", [27] = "pptime", [28] = "pptext" },
            // the power play time's field ends past its black box (x 42.25–77, slanted right edge): moved left to sit inside
            6, 29, [(14, "fe/SMLCAP14.ffn"), (16, "fe/SMLCAP16.ffn"), (18, "fe/SMLCAP18.ffn")], false, 0, PpTimeDx: -6),
        new("nhl06", "NHL 06", SourceKind.Nhl06Disc,
            new() { [39] = "away", [38] = "awayscore", [40] = "home", [41] = "homescore", [36] = "time", [37] = "period", [7] = "msg", [13] = "pptime", [14] = "pptext" },
            8, 18, [(18, "fe/gamefont.ffn")], true, 0),
        // NHL 07 sets its text this much lower than the fields say (measured on the PC game: the
        // capitals sit in the middle of the bar).
        new("nhl07", "NHL 07", SourceKind.Nhl07Disc,
            new() { [18] = "away", [16] = "awayscore", [19] = "home", [17] = "homescore", [14] = "time", [15] = "period", [25] = "msg", [6] = "pptime", [7] = "pptext" },
            26, 9, [], true, 9.7f),
    ];

    /// <summary>The designs the player's discs give (ids as in the launcher setting): nhl05, nhl06, nhl07.</summary>
    /// <summary>The designs the last game build took from the discs (in the order NHL 2005, 06, 07).</summary>
    public static List<string> Imported(Install.Workspace ws) =>
        Designs.Where(d => File.Exists(Path.Combine(LegacyImport.Dir(ws), "game", GameDir, d.Id, "layout.txt"))).Select(d => d.Id).ToList();

    public static IEnumerable<string> Available(SourceInventory inv) => Designs.Where(d => inv.Get(d.Disc) is not null).Select(d => d.Id);

    /// <summary>Writes the designs of the discs there are into <paramref name="gameRoot"/>\steelblades\scoreboard. Returns how many.</summary>
    public static int Run(SourceInventory inv, string gameRoot, IProgress<string>? log)
    {
        int n = 0;
        foreach (var design in Designs)
        {
            if (inv.Get(design.Disc) is not { } disc) continue;
            try
            {
                var dir = Path.Combine(gameRoot, GameDir, design.Id);
                Write(design, f => LegacyImport.GameFile(disc.Path, f), dir);
                log?.Report(UiText.T($"  Anzeigetafel aus {design.Name}", $"  Score clock from {design.Name}"));
                n++;
            }
            catch (Exception ex) when (ex is InvalidDataException or IOException or ArgumentException or IndexOutOfRangeException or KeyNotFoundException)
            {
                log?.Report(UiText.T($"  Anzeigetafel aus {design.Name} nicht lesbar: {ex.Message}", $"  Score clock of {design.Name} unreadable: {ex.Message}"));
            }
        }
        return n;
    }

    /// <summary>One design from the game's files (paths with '/') into <paramref name="dir"/>.</summary>
    public static void Write(string id, Func<string, byte[]?> gameFile, string dir) => Write(Designs.Single(d => d.Id == id), gameFile, dir);

    private static void Write(Design design, Func<string, byte[]?> gameFile, string dir)
    {
        var gameapt = gameFile("fe/gameapt.viv") ?? throw new InvalidDataException("fe/gameapt.viv missing");
        var lib = new Movie(Member(gameapt, "NHLInGameLib.big"), null);
        var movie = new Movie(Member(gameapt, "ScoreClockAptSetVar.big"), lib);
        Directory.CreateDirectory(dir);
        var layout = new StringBuilder();
        layout.Append(CultureInfo.InvariantCulture, $"design {design.Id}\nscale {K}\nupper {(design.Upper ? 1 : 0)}\n");

        // fonts: the bitmap fonts by point size, or NHL 07's TrueType font rendered at 64 px
        var fonts = new List<Font>();
        foreach (var (pt, file) in design.BitmapFonts)
            fonts.Add(Font.FromFfn(gameFile(file) ?? throw new InvalidDataException($"{file} missing"), pt));
        if (fonts.Count == 0) fonts.Add(Font.FromTtf(Member(Member(gameapt, "fonts.big"), "", ".ttf"), Path.Combine(dir, "font.ttf.tmp")));
        for (int i = 0; i < fonts.Count; i++)
        {
            File.WriteAllBytes(Path.Combine(dir, $"font{i}.png"), Picture.SavePng(fonts[i].Atlas));
            layout.Append(CultureInfo.InvariantCulture, $"font {i} font{i}.png {fonts[i].Pt}\n");
            foreach (var (code, g) in fonts[i].Glyphs.OrderBy(g => g.Key))
                layout.Append(CultureInfo.InvariantCulture, $"glyph {i} {code} {g.X} {g.Y} {g.W} {g.H} {g.Left} {g.Top} {g.Adv}\n");
        }

        foreach (var (layer, file) in new[] { ("board", "board.png"), ("msg", "msg.png"), ("pp", "pp.png") })
        {
            var r = new Renderer(movie, design, layer);
            r.Run();
            if (r.Canvas.Crop() is { } crop)
            {
                File.WriteAllBytes(Path.Combine(dir, file), Picture.SavePng(crop.Image));
                layout.Append(CultureInfo.InvariantCulture, $"layer {layer} {file} {F(crop.X / (float)K)} {F(crop.Y / (float)K)}\n");
            }
            else if (r.Fields.Count > 0) layout.Append(CultureInfo.InvariantCulture, $"layer {layer} - 0 0\n");  // text only (NHL 07's message line)
            else continue;
            foreach (var f in r.Fields)
            {
                int fi = design.BitmapFonts.Length == 0 ? 0
                    // the smallest size at least as big as the field's (a bitmap font scaled down keeps its spacing), else the biggest
                    : Array.IndexOf(design.BitmapFonts, design.BitmapFonts.Where(b => b.Pt >= f.Size - 0.01f).DefaultIfEmpty(design.BitmapFonts[^1]).MinBy(b => b.Pt)!);
                float fontScale = f.Size / fonts[fi].Pt * f.Scale;  // movie units per font pixel
                layout.Append(CultureInfo.InvariantCulture,
                    $"field {f.Role} {layer} {fi} {F(f.X + (f.Role == "pptime" ? design.PpTimeDx : 0))} {F(f.Y + design.TextDy)} {F(f.W)} {f.Align} {f.Argb:x8} {F(fontScale)}\n");
            }
        }
        File.WriteAllText(Path.Combine(dir, "layout.txt"), layout.ToString());
    }

    private static string F(float v) => v.ToString("0.###", CultureInfo.InvariantCulture);

    /// <summary>A member of a BIGF archive (RefPack-packed or not): by name, or the first one whose name ends with <paramref name="suffix"/>.</summary>
    private static byte[] Member(byte[] archive, string name, string? suffix = null)
    {
        foreach (var e in VivArchive.Parse(archive))
            if (suffix is null ? e.Name.Equals(name, StringComparison.OrdinalIgnoreCase) : e.Name.EndsWith(suffix, StringComparison.OrdinalIgnoreCase))
                return RefPack.Unwrap(archive.AsSpan(checked((int)e.Offset), checked((int)e.Size)).ToArray());
        throw new InvalidDataException($"'{suffix ?? name}' not in the archive");
    }

    // ------------------------------------------------------------------ APT movie

    private sealed class Movie
    {
        public readonly byte[] D;
        public readonly Dictionary<int, int> Chars = [];
        public readonly int Width, Height;
        public readonly List<List<int>> RootFrames;
        public readonly Dictionary<int, string> Imports = [];
        public readonly Dictionary<string, int> Exports = new(StringComparer.Ordinal);
        public readonly Dictionary<string, List<Submesh>> Geometries;
        public readonly Dictionary<string, float[]> Textures = new(StringComparer.Ordinal);  // RGBA 0..1
        public readonly Dictionary<string, (int W, int H)> TextureSizes = new(StringComparer.Ordinal);
        public readonly Movie? Lib;

        public Movie(byte[] big, Movie? lib)
        {
            Lib = lib;
            byte[]? apt = null, cst = null, ebo = null, fsh = null;
            foreach (var e in VivArchive.Parse(big))
            {
                var data = big.AsSpan(checked((int)e.Offset), checked((int)e.Size)).ToArray();
                switch (Path.GetExtension(e.Name).ToLowerInvariant())
                {
                    case ".apt": apt = data; break;
                    case ".const": cst = data; break;
                    case ".ebo": ebo = data; break;
                    case ".fsh": fsh = data; break;
                }
            }
            if (apt is null || cst is null || ebo is null || fsh is null) throw new InvalidDataException("APT movie incomplete");
            D = apt;
            if (!Encoding.ASCII.GetString(cst, 0, 17).Equals("Apt constant file", StringComparison.Ordinal)) throw new InvalidDataException("not an APT constant file");
            int entry = I32(cst, 20);
            Check(entry, 9);
            int fc = U(entry + 8), fp = U(entry + 12), cc = U(entry + 20), cp = U(entry + 24);
            Width = U(entry + 28);
            Height = U(entry + 32);
            for (int i = 0; i < cc; i++) Chars[i] = U(cp + 4 * i);
            RootFrames = Frames(fc, fp);
            int ic = U(entry + 40), ip = U(entry + 44), ec = U(entry + 48), ep = U(entry + 52);
            for (int i = 0; i < ic; i++) Imports[U(ip + 16 * i + 8)] = Str(U(ip + 16 * i + 4));
            for (int i = 0; i < ec; i++) Exports[Str(U(ep + 8 * i))] = U(ep + 8 * i + 4);
            Geometries = Ebo(ebo);
            foreach (var t in Fsh.Entries(fsh))
            {
                var img = Fsh.Decode(fsh, t);
                var px = new float[img.Width * img.Height * 4];
                for (int i = 0; i < img.Width * img.Height; i++)
                {
                    px[i * 4] = img.Pixels[i * 4 + 2] / 255f;
                    px[i * 4 + 1] = img.Pixels[i * 4 + 1] / 255f;
                    px[i * 4 + 2] = img.Pixels[i * 4] / 255f;
                    px[i * 4 + 3] = img.Pixels[i * 4 + 3] / 255f;
                }
                Textures[t.Name] = px;
                TextureSizes[t.Name] = (img.Width, img.Height);
            }
        }

        public int U(int o) => checked((int)BinaryPrimitives.ReadUInt32LittleEndian(D.AsSpan(o)));
        public int I(int o) => BinaryPrimitives.ReadInt32LittleEndian(D.AsSpan(o));
        public float Fl(int o) => BinaryPrimitives.ReadSingleLittleEndian(D.AsSpan(o));
        public uint Col(int o) => BinaryPrimitives.ReadUInt32LittleEndian(D.AsSpan(o));
        private static int I32(byte[] b, int o) => BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(o));

        public string Str(int o)
        {
            if (o <= 0 || o >= D.Length) return "";
            int e = Array.IndexOf(D, (byte)0, o);
            return Encoding.Latin1.GetString(D, o, (e < 0 ? D.Length : e) - o);
        }

        private void Check(int o, int type)
        {
            if (U(o) != type || Col(o + 4) != 0x09876543) throw new InvalidDataException($"APT: no character of type {type} at {o:x}");
        }

        public int Type(int id) => Chars.TryGetValue(id, out var o) && o != 0 && Col(o + 4) == 0x09876543 ? U(o) : 0;
        public int At(int id) => Chars[id];

        /// <summary>Frames: per frame the item pointers.</summary>
        public List<List<int>> Frames(int count, int ptr)
        {
            var list = new List<List<int>>(count);
            for (int i = 0; i < count; i++)
            {
                int n = U(ptr + 8 * i), items = U(ptr + 8 * i + 4);
                var f = new List<int>(n);
                for (int j = 0; j < n; j++) f.Add(U(items + 4 * j));
                list.Add(f);
            }
            return list;
        }

        /// <summary>(movie, character id) of a character, following an import into the library.</summary>
        public (Movie M, int Id) Resolve(int id)
        {
            if (Type(id) != 0) return (this, id);
            if (Lib is not null && Imports.TryGetValue(id, out var name) && Lib.Exports.TryGetValue(name, out var lid) && Lib.Type(lid) != 0) return (Lib, lid);
            return (this, -1);
        }

        /// <summary>The .ebo's geometries by symbol name, each its quads.</summary>
        private static Dictionary<string, List<Submesh>> Ebo(byte[] b)
        {
            int U32(int o) => (int)Math.Min(BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(o)), int.MaxValue);
            float F32(int o) => BinaryPrimitives.ReadSingleLittleEndian(b.AsSpan(o));
            int sym = U32(0x1C), strs = U32(0x20);
            string S(int o)
            {
                int e = Array.IndexOf(b, (byte)0, o);
                return Encoding.Latin1.GetString(b, o, e - o);
            }
            var symbols = new List<(string Name, int At)>();
            for (int o = sym; o + 12 <= strs; o += 12)
                symbols.Add((S(strs + U32(o + 4)), o + 12 + BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(o + 8))));
            symbols.Sort((x, y) => x.At.CompareTo(y.At));
            var subs = new List<(int At, Submesh S)>();
            for (int o = 0; o + 40 < b.Length; o += 4)
            {
                if (U32(o) != 5 || U32(o + 16) != 4 || U32(o + 20) != 2) continue;
                int vb = U32(o + 4), cb = U32(o + 8), mat = U32(o + 24);
                if (vb >= b.Length - 12 || cb >= b.Length - 12 || mat >= b.Length - 64) continue;
                int size = U32(vb), stride = U32(vb + 4), ptr = U32(vb + 8);
                if (stride != 12 || size % 12 != 0 || size == 0 || ptr + size > b.Length) continue;
                var pos = new (float X, float Y)[size / 12];
                for (int i = 0; i < pos.Length; i++) pos[i] = (F32(ptr + 12 * i), F32(ptr + 12 * i + 4));
                int csize = U32(cb), cstride = U32(cb + 4), cptr = U32(cb + 8);
                var cols = new uint[cstride == 4 && cptr + csize <= b.Length ? csize / 4 : 0];
                for (int i = 0; i < cols.Length; i++) cols[i] = BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(cptr + 4 * i));
                var m = new float[16];
                for (int i = 0; i < 16; i++) m[i] = F32(mat + 4 * i);
                string? tex = null;
                int tv = U32(o + 32);
                if (strs + tv < b.Length)
                {
                    var name = S(strs + tv);
                    var digits = new string(name.Reverse().TakeWhile(char.IsAsciiDigit).Reverse().ToArray());
                    var prefix = name[..^digits.Length];
                    if (digits.Length > 0 && (prefix.EndsWith("aptsetvar", StringComparison.Ordinal) || prefix.EndsWith("lib", StringComparison.Ordinal))) tex = digits;
                }
                subs.Add((o, new Submesh(pos, cols, m, tex)));
            }
            var res = new Dictionary<string, List<Submesh>>(StringComparer.Ordinal);
            for (int i = 0; i < symbols.Count; i++)
            {
                int end = i + 1 < symbols.Count ? symbols[i + 1].At : b.Length;
                res[symbols[i].Name] = [.. subs.Where(s => s.At >= symbols[i].At && s.At < end).Select(s => s.S)];
            }
            return res;
        }
    }

    private sealed record Submesh((float X, float Y)[] Pos, uint[] Cols, float[] Mat, string? Tex);

    // ------------------------------------------------------------------ drawing

    private readonly record struct Xf(float A, float B, float C, float D, float Tx, float Ty)
    {
        public static readonly Xf Identity = new(1, 0, 0, 1, 0, 0);
        public Xf Then(Xf q) => new(A * q.A + C * q.B, B * q.A + D * q.B, A * q.C + C * q.D, B * q.C + D * q.D, A * q.Tx + C * q.Ty + Tx, B * q.Tx + D * q.Ty + Ty);
    }

    /// <summary>Colour transform: multiply, then add (r, g, b, a).</summary>
    private readonly record struct Cx(Vec4 Mul, Vec4 Add)
    {
        public static readonly Cx Identity = new(new(1, 1, 1, 1), new(0, 0, 0, 0));
        public Cx Inner(uint mul, uint add) { var m = Vec4.Argb(mul); return new(m * Mul, Vec4.Argb(add) * Mul + Add); }
        public Vec4 Apply(Vec4 c) => (c * Mul + Add).Clamp();
    }

    private readonly record struct Vec4(float R, float G, float B, float A)
    {
        public static Vec4 Argb(uint c) => new(((c >> 16) & 255) / 255f, ((c >> 8) & 255) / 255f, (c & 255) / 255f, (c >> 24) / 255f);
        public static Vec4 operator *(Vec4 x, Vec4 y) => new(x.R * y.R, x.G * y.G, x.B * y.B, x.A * y.A);
        public static Vec4 operator *(Vec4 x, float k) => new(x.R * k, x.G * k, x.B * k, x.A * k);
        public static Vec4 operator +(Vec4 x, Vec4 y) => new(x.R + y.R, x.G + y.G, x.B + y.B, x.A + y.A);
        public Vec4 Clamp() => new(Math.Clamp(R, 0, 1), Math.Clamp(G, 0, 1), Math.Clamp(B, 0, 1), Math.Clamp(A, 0, 1));
        public uint ToArgb() => ((uint)MathF.Round(A * 255) << 24) | ((uint)MathF.Round(R * 255) << 16) | ((uint)MathF.Round(G * 255) << 8) | (uint)MathF.Round(B * 255);
    }

    private sealed class Canvas(int w, int h)
    {
        public readonly int W = w, H = h;
        public readonly float[] Px = new float[w * h * 4];

        public void Blend(int x, int y, Vec4 c)
        {
            if (x < 0 || y < 0 || x >= W || y >= H || c.A <= 0) return;
            int i = (y * W + x) * 4;
            float a = c.A, ia = 1 - a;
            Px[i] = c.R * a + Px[i] * ia;
            Px[i + 1] = c.G * a + Px[i + 1] * ia;
            Px[i + 2] = c.B * a + Px[i + 2] * ia;
            Px[i + 3] = a + Px[i + 3] * ia;
        }

        /// <summary>The drawn part (with a 2 px margin) as straight-alpha BGRA, or null when nothing was drawn.</summary>
        public (Bgra32 Image, int X, int Y)? Crop()
        {
            int x0 = W, y0 = H, x1 = -1, y1 = -1;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++)
                    if (Px[(y * W + x) * 4 + 3] > 0.5f / 255)
                    {
                        x0 = Math.Min(x0, x); x1 = Math.Max(x1, x);
                        y0 = Math.Min(y0, y); y1 = Math.Max(y1, y);
                    }
            if (x1 < 0) return null;
            x0 = Math.Max(0, x0 - 2); y0 = Math.Max(0, y0 - 2); x1 = Math.Min(W - 1, x1 + 2); y1 = Math.Min(H - 1, y1 + 2);
            int w = x1 - x0 + 1, h = y1 - y0 + 1;
            var px = new byte[w * h * 4];
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    int s = ((y0 + y) * W + x0 + x) * 4, d = (y * w + x) * 4;
                    float a = Px[s + 3];
                    if (a <= 0) continue;
                    // the canvas holds colour × coverage (blended over transparent black): back to straight alpha
                    px[d] = B(Px[s + 2] / a); px[d + 1] = B(Px[s + 1] / a); px[d + 2] = B(Px[s] / a); px[d + 3] = B(a);
                }
            return (new Bgra32(w, h, px), x0, y0);
        }

        private static byte B(float v) => (byte)Math.Clamp(MathF.Round(v * 255), 0, 255);
    }

    private sealed record Field(string Role, float X, float Y, float W, float Size, float Scale, int Align, uint Argb);

    /// <summary>Draws one layer of a design: the board (without the panels), or only a panel ("msg", "pp").</summary>
    private sealed class Renderer(Movie root, Design design, string layer)
    {
        public readonly Canvas Canvas = new(root.Width * K, root.Height * K);
        public readonly List<Field> Fields = [];

        public void Run() => Timeline(root, root.RootFrames, Xf.Identity, Cx.Identity, layer == "board");

        /// <summary>The display list after the last frame: depth → (character, matrix, colour).</summary>
        private static SortedDictionary<int, (int Char, Xf M, uint Mul, uint Add, bool HasCx)> DisplayList(Movie m, List<List<int>> frames)
        {
            var list = new SortedDictionary<int, (int, Xf, uint, uint, bool)>();
            foreach (var frame in frames)
                foreach (int it in frame)
                {
                    int kind = m.U(it);
                    if (kind == 4) { list.Remove(m.I(it + 4)); continue; }
                    if (kind != 3) continue;
                    int flags = m.U(it + 4), depth = m.I(it + 8), ch = m.I(it + 12);
                    var xf = new Xf(m.Fl(it + 16), m.Fl(it + 20), m.Fl(it + 24), m.Fl(it + 28), m.Fl(it + 32), m.Fl(it + 36));
                    uint mul = m.Col(it + 40), add = m.Col(it + 44);
                    if ((flags & 1) != 0 && list.TryGetValue(depth, out var old))
                    {
                        // a move: what this item has replaces what the depth had
                        list[depth] = ((flags & 2) != 0 ? ch : old.Item1, (flags & 4) != 0 ? xf : old.Item2,
                                       (flags & 8) != 0 ? mul : old.Item3, (flags & 8) != 0 ? add : old.Item4, (flags & 8) != 0 || old.Item5);
                    }
                    else if ((flags & 2) != 0)
                        list[depth] = (ch, xf, mul, add, (flags & 8) != 0);
                }
            return list;
        }

        private void Timeline(Movie m, List<List<int>> frames, Xf M, Cx cx, bool drawing)
        {
            foreach (var (_, item) in DisplayList(m, frames))
            {
                if (item.Char < 0) continue;
                bool inner = drawing;
                if (m == root)
                {
                    bool panel = item.Char == design.MsgSprite || item.Char == design.PpSprite;
                    if (layer == "board" && panel) continue;
                    if (layer == "msg" && item.Char == design.MsgSprite) inner = true;
                    if (layer == "pp" && item.Char == design.PpSprite) inner = true;
                }
                var (mv, id) = m.Resolve(item.Char);
                if (id < 0) continue;
                var M2 = M.Then(item.M);
                var cx2 = item.HasCx ? cx.Inner(item.Mul, item.Add) : cx;
                int o = mv.At(id);
                switch (mv.Type(id))
                {
                    case 1 when inner:  // Shape
                        if (mv.Geometries.TryGetValue((mv.U(o + 24) - 1).ToString(CultureInfo.InvariantCulture), out var subs))
                            foreach (var s in subs) Quad(mv, s, M2, cx2);
                        break;
                    case 5:  // Sprite
                        Timeline(mv, mv.Frames(mv.U(o + 8), mv.U(o + 12)), M2, cx2, inner);
                        break;
                    case 2 when inner && mv == root && design.Fields.TryGetValue(id, out var role):  // EditText
                        float x0 = mv.Fl(o + 8), y0 = mv.Fl(o + 12), x1 = mv.Fl(o + 16);
                        var colour = cx2.Apply(Vec4.Argb(mv.Col(o + 32)));
                        Fields.Add(new Field(role, M2.A * (x0 + 2) + M2.Tx, M2.D * (y0 + 2) + M2.Ty, (x1 - x0 - 4) * M2.A,
                                             mv.Fl(o + 36), M2.D, mv.I(o + 28), colour.ToArgb()));
                        break;
                }
            }
        }

        private void Quad(Movie mv, Submesh s, Xf M, Cx cx)
        {
            float minX = s.Pos.Min(p => p.X), maxX = s.Pos.Max(p => p.X), minY = s.Pos.Min(p => p.Y), maxY = s.Pos.Max(p => p.Y);
            float det = M.A * M.D - M.B * M.C;
            if (MathF.Abs(det) < 1e-9f) return;
            float bx0 = float.MaxValue, by0 = float.MaxValue, bx1 = float.MinValue, by1 = float.MinValue;
            foreach (var (x, y) in new[] { (minX, minY), (maxX, minY), (minX, maxY), (maxX, maxY) })
            {
                float X = (M.A * x + M.C * y + M.Tx) * K, Y = (M.B * x + M.D * y + M.Ty) * K;
                bx0 = MathF.Min(bx0, X); bx1 = MathF.Max(bx1, X); by0 = MathF.Min(by0, Y); by1 = MathF.Max(by1, Y);
            }
            int X0 = Math.Max(0, (int)MathF.Floor(bx0)), X1 = Math.Min(Canvas.W, (int)MathF.Ceiling(bx1));
            int Y0 = Math.Max(0, (int)MathF.Floor(by0)), Y1 = Math.Min(Canvas.H, (int)MathF.Ceiling(by1));
            float[]? tex = s.Tex is not null && mv.Textures.TryGetValue(s.Tex, out var t) ? t : null;
            var (tw, th) = tex is not null ? mv.TextureSizes[s.Tex!] : (0, 0);
            bool gouraud = s.Cols.Length >= 4 && s.Cols.Distinct().Count() > 1;
            Vec4 flat = s.Cols.Length > 0 ? Vec4.Argb(s.Cols[0]) : new(1, 1, 1, 1);
            var corner = new Vec4[4];  // (x low, y low), (x high, y low), (x low, y high), (x high, y high)
            if (gouraud)
            {
                for (int i = 0; i < 4; i++) corner[i] = new(1, 1, 1, 1);
                for (int i = 0; i < Math.Min(s.Pos.Length, s.Cols.Length); i++)
                    corner[(s.Pos[i].X > (minX + maxX) / 2 ? 1 : 0) + (s.Pos[i].Y > (minY + maxY) / 2 ? 2 : 0)] = Vec4.Argb(s.Cols[i]);
            }
            var m = s.Mat;
            for (int py = Y0; py < Y1; py++)
                for (int px = X0; px < X1; px++)
                {
                    float sx = (px + 0.5f) / K - M.Tx, sy = (py + 0.5f) / K - M.Ty;
                    float lx = (M.D * sx - M.C * sy) / det, ly = (-M.B * sx + M.A * sy) / det;
                    if (lx < minX || lx > maxX || ly < minY || ly > maxY) continue;
                    Vec4 c = new(1, 1, 1, 1);
                    if (tex is not null)
                    {
                        float u = m[0] * lx + m[1] * ly + m[3] - 0.5f, v = m[4] * lx + m[5] * ly + m[7] - 0.5f;
                        u = Math.Clamp(u, 0, tw - 1); v = Math.Clamp(v, 0, th - 1);
                        int u0 = (int)u, v0 = (int)v, u1 = Math.Min(u0 + 1, tw - 1), v1 = Math.Min(v0 + 1, th - 1);
                        float fu = u - u0, fv = v - v0;
                        Vec4 T(int x, int y) { int i = (y * tw + x) * 4; return new(tex[i], tex[i + 1], tex[i + 2], tex[i + 3]); }
                        c = (T(u0, v0) * (1 - fu) + T(u1, v0) * fu) * (1 - fv) + (T(u0, v1) * (1 - fu) + T(u1, v1) * fu) * fv;
                    }
                    if (gouraud)
                    {
                        float fx = Math.Clamp((lx - minX) / MathF.Max(maxX - minX, 1e-6f), 0, 1), fy = Math.Clamp((ly - minY) / MathF.Max(maxY - minY, 1e-6f), 0, 1);
                        c = c * ((corner[0] * (1 - fx) + corner[1] * fx) * (1 - fy) + (corner[2] * (1 - fx) + corner[3] * fx) * fy);
                    }
                    else c = c * flat;
                    Canvas.Blend(px, py, cx.Apply(c));
                }
        }
    }

    // ------------------------------------------------------------------ fonts

    private sealed record Glyph(int X, int Y, int W, int H, int Left, int Top, int Adv);

    /// <summary>A font as a picture (white, alpha = coverage) with its glyphs; Pt = the size it is drawn at, in font pixels.</summary>
    private sealed record Font(float Pt, Bgra32 Atlas, Dictionary<int, Glyph> Glyphs)
    {
        /// <summary>EA bitmap font (FntF): glyph table from 0x80 (16 bytes in NHL 2005/06, 12 in NHL 07), ARGB4444 atlas at [0x1C].</summary>
        public static Font FromFfn(byte[] d, float pt)
        {
            if (Encoding.ASCII.GetString(d, 0, 4) != "FntF") throw new InvalidDataException("not an EA font");
            int n = BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(10));
            int ascent = d[0x12];
            int at = BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(0x1C));
            int size = 0x80 + 16 * n <= at ? 16 : 12;
            var glyphs = new Dictionary<int, Glyph>();
            for (int i = 0; i < n; i++)
            {
                var g = d.AsSpan(0x80 + size * i);
                int code = BinaryPrimitives.ReadUInt16LittleEndian(g), w = g[2], h = g[3];
                int x = BinaryPrimitives.ReadUInt16LittleEndian(g[4..]), y = BinaryPrimitives.ReadUInt16LittleEndian(g[6..]);
                glyphs[code] = size == 16
                    ? new Glyph(x, y, w, h, (sbyte)g[9], (sbyte)g[10] + ascent, BinaryPrimitives.ReadUInt16LittleEndian(g[14..]))
                    : new Glyph(x, y, w, h, (sbyte)g[9], g[10], g[8]);
            }
            if (d[at] != 0x6D) throw new InvalidDataException($"font picture format 0x{d[at]:X2}");
            int aw = BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(at + 4)), ah = BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(at + 6));
            var px = new byte[aw * ah * 4];
            for (int i = 0; i < aw * ah; i++)
            {
                int v = BinaryPrimitives.ReadUInt16LittleEndian(d.AsSpan(at + 16 + 2 * i));
                px[i * 4] = (byte)((v & 15) * 17);
                px[i * 4 + 1] = (byte)(((v >> 4) & 15) * 17);
                px[i * 4 + 2] = (byte)(((v >> 8) & 15) * 17);
                px[i * 4 + 3] = (byte)(((v >> 12) & 15) * 17);
            }
            return new Font(pt, new Bgra32(aw, ah, px), glyphs);
        }

        public const int TtfPx = 64;

        /// <summary>A TrueType font rendered by GDI at <see cref="TtfPx"/> pixels per em (Latin-1).</summary>
        public static Font FromTtf(byte[] ttf, string tempFile)
        {
            File.WriteAllBytes(tempFile, ttf);
            try
            {
                if (Gdi.AddFontResourceEx(tempFile, Gdi.FR_PRIVATE, 0) == 0) throw new InvalidDataException("TrueType font not accepted");
                try { return Render(FamilyName(ttf)); }
                finally { Gdi.RemoveFontResourceEx(tempFile, Gdi.FR_PRIVATE, 0); }
            }
            finally { File.Delete(tempFile); }
        }

        private static Font Render(string family)
        {
            var dc = Gdi.CreateCompatibleDC(0);
            var font = Gdi.CreateFont(-TtfPx, 0, 0, 0, 0, 0, 0, 0, 1 /*DEFAULT_CHARSET*/, 0, 0, 4 /*ANTIALIASED*/, 0, family);
            try
            {
                Gdi.SelectObject(dc, font);
                Gdi.GetTextMetrics(dc, out var tm);
                var glyphs = new Dictionary<int, Glyph>();
                var bitmaps = new List<(int Code, int W, int H, byte[] Gray, int Left, int Top, int Adv)>();
                var identity = new Gdi.MAT2 { eM11 = new Gdi.FIXED { value = 1 }, eM22 = new Gdi.FIXED { value = 1 } };
                for (int code = 32; code < 256; code++)
                {
                    if (code >= 127 && code < 160) continue;
                    uint need = Gdi.GetGlyphOutline(dc, (uint)code, 6 /*GGO_GRAY8_BITMAP*/, out var gm, 0, IntPtr.Zero, ref identity);
                    if (need == uint.MaxValue) continue;
                    var buf = new byte[need];
                    if (need > 0)
                    {
                        var h = GCHandle.Alloc(buf, GCHandleType.Pinned);
                        try { Gdi.GetGlyphOutline(dc, (uint)code, 6, out gm, need, h.AddrOfPinnedObject(), ref identity); }
                        finally { h.Free(); }
                    }
                    int w = need > 0 ? (int)gm.gmBlackBoxX : 0, hh = need > 0 ? (int)gm.gmBlackBoxY : 0;
                    var gray = new byte[w * hh];
                    int pitch = (w + 3) & ~3;
                    for (int y = 0; y < hh; y++)
                        for (int x = 0; x < w; x++) gray[y * w + x] = (byte)Math.Min(255, buf[y * pitch + x] * 255 / 64);
                    bitmaps.Add((code, w, hh, gray, gm.gmptGlyphOrigin.x, tm.tmAscent - gm.gmptGlyphOrigin.y, gm.gmCellIncX));
                }
                // shelf packing into a 1024-wide picture
                const int AW = 1024;
                int px0 = 1, py0 = 1, row = 0;
                var places = new List<(int X, int Y)>();
                foreach (var b in bitmaps)
                {
                    if (px0 + b.W + 1 > AW) { px0 = 1; py0 += row + 1; row = 0; }
                    places.Add((px0, py0));
                    px0 += b.W + 1;
                    row = Math.Max(row, b.H);
                }
                int AH = 1;
                while (AH < py0 + row + 1) AH *= 2;
                var px = new byte[AW * AH * 4];
                for (int i = 0; i < bitmaps.Count; i++)
                {
                    var b = bitmaps[i];
                    var (X, Y) = places[i];
                    for (int y = 0; y < b.H; y++)
                        for (int x = 0; x < b.W; x++)
                        {
                            int o = ((Y + y) * AW + X + x) * 4;
                            px[o] = px[o + 1] = px[o + 2] = 255;
                            px[o + 3] = b.Gray[y * b.W + x];
                        }
                    glyphs[b.Code] = new Glyph(X, Y, b.W, b.H, b.Left, b.Top, b.Adv);
                }
                return new Font(TtfPx, new Bgra32(AW, AH, px), glyphs);
            }
            finally
            {
                Gdi.DeleteObject(font);
                Gdi.DeleteDC(dc);
            }
        }

        /// <summary>The family name (name id 1, Windows Unicode) of a TrueType font.</summary>
        private static string FamilyName(byte[] ttf)
        {
            int tables = BinaryPrimitives.ReadUInt16BigEndian(ttf.AsSpan(4));
            for (int i = 0; i < tables; i++)
            {
                int rec = 12 + 16 * i;
                if (Encoding.ASCII.GetString(ttf, rec, 4) != "name") continue;
                int at = BinaryPrimitives.ReadInt32BigEndian(ttf.AsSpan(rec + 8));
                int count = BinaryPrimitives.ReadUInt16BigEndian(ttf.AsSpan(at + 2)), strings = at + BinaryPrimitives.ReadUInt16BigEndian(ttf.AsSpan(at + 4));
                for (int j = 0; j < count; j++)
                {
                    var r = ttf.AsSpan(at + 6 + 12 * j);
                    int platform = BinaryPrimitives.ReadUInt16BigEndian(r), nameId = BinaryPrimitives.ReadUInt16BigEndian(r[6..]);
                    int len = BinaryPrimitives.ReadUInt16BigEndian(r[8..]), off = BinaryPrimitives.ReadUInt16BigEndian(r[10..]);
                    if (platform == 3 && nameId == 1) return Encoding.BigEndianUnicode.GetString(ttf, strings + off, len);
                }
            }
            throw new InvalidDataException("TrueType font without a family name");
        }
    }

    private static class Gdi
    {
        public const uint FR_PRIVATE = 0x10;
        [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] public static extern int AddFontResourceEx(string name, uint fl, IntPtr res);
        [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] public static extern bool RemoveFontResourceEx(string name, uint fl, IntPtr res);
        [DllImport("gdi32.dll")] public static extern IntPtr CreateCompatibleDC(IntPtr dc);
        [DllImport("gdi32.dll")] public static extern bool DeleteDC(IntPtr dc);
        [DllImport("gdi32.dll")] public static extern IntPtr SelectObject(IntPtr dc, IntPtr obj);
        [DllImport("gdi32.dll")] public static extern bool DeleteObject(IntPtr obj);
        [DllImport("gdi32.dll", CharSet = CharSet.Unicode)]
        public static extern IntPtr CreateFont(int h, int w, int esc, int orient, int weight, uint italic, uint underline, uint strike, uint charset,
                                               uint outPrecision, uint clipPrecision, uint quality, uint pitchAndFamily, string face);
        [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] public static extern bool GetTextMetrics(IntPtr dc, out TEXTMETRIC tm);
        [DllImport("gdi32.dll", CharSet = CharSet.Unicode)]
        public static extern uint GetGlyphOutline(IntPtr dc, uint ch, uint format, out GLYPHMETRICS gm, uint size, IntPtr buffer, ref MAT2 mat);

        [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
        [StructLayout(LayoutKind.Sequential)] public struct GLYPHMETRICS { public uint gmBlackBoxX, gmBlackBoxY; public POINT gmptGlyphOrigin; public short gmCellIncX, gmCellIncY; }
        [StructLayout(LayoutKind.Sequential)] public struct FIXED { public short fract, value; }
        [StructLayout(LayoutKind.Sequential)] public struct MAT2 { public FIXED eM11, eM12, eM21, eM22; }
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct TEXTMETRIC
        {
            public int tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth, tmMaxCharWidth, tmWeight, tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
            public char tmFirstChar, tmLastChar, tmDefaultChar, tmBreakChar;
            public byte tmItalic, tmUnderlined, tmStruckOut, tmPitchAndFamily, tmCharSet;
        }
    }
}
