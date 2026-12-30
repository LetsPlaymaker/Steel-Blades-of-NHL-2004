using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using SteelBlades.Core.Archives;
using SteelBlades.Core.Data;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// 3D faces from NHL 06 / NHL 07 for players who have none in NHL 2004, per roster season.
///
/// NHL 2004 builds the name FACE%04d.viv from the player's ART_ (nhl2004.exe 0x5A69FF) and looks for it
/// in gamedata\face2004.viv; without one it takes a random generic head for his skin tone. A head is
/// FACEnnnn.ord (model) + .orl + L&lt;n&gt;.fsh (FAC0, 128×128 DXT1, 4 mips; the new ones 256×256); only the symbol name FACEnnnn
/// inside the model files belongs to the player. So a new head is a template head (<see cref="Template"/>)
/// with renamed symbols and the player's face as texture.
///
/// NHL 06/07 keep their faces in gamedata\faces.viv: FACEnnnn.fsh, 256×256, the same unwrapped head
/// but with the face in the upper two thirds, eyeballs and teeth as separate pictures and closed lids.
/// <see cref="Warp"/> moves it onto NHL 2004's layout (thin-plate spline over landmarks measured on the
/// mean faces of both games, shifted for each face by its own eye and nose rows) and sets the eyeballs
/// into the lids (docs\10-nachfolger-import.md, "3D-Gesichter").
///
/// Who gets one: every player of a season's roster whose ART_ has no head in NHL 2004, found by name in
/// NHL 06 or NHL 07 (the game closer to the season first). An ART_ shared by several players of the
/// season (generic numbers of minor-league players) gets none. Faces used for several players in their
/// own game (placeholders) are left out. Each season gets its own face2004.viv, as the same ART_ can be
/// another player in another season.
/// </summary>
public static class FaceImport
{
    public const string Face2004Viv = @"gamedata\face2004.viv";
    private const int Template = 13;

    public sealed record Source(string Game, byte[] Tdb, byte[] FacesViv);

    private static string Dir(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "faces");
    private static string SeasonFile(Install.Workspace ws, string season) => Path.Combine(Dir(ws), $"{season}.viv");
    private static string ListPath(Install.Workspace ws) => Path.Combine(Dir(ws), "faces.json");

    /// <summary>face2004.viv of the picked season, if it has new heads.</summary>
    public static Install.OverlayFile? Overlay(Install.Workspace ws, string season)
    {
        Dictionary<string, string>? list;
        try { list = File.Exists(ListPath(ws)) ? JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(ListPath(ws))) : null; }
        catch (JsonException) { return null; }
        if (list is null || !list.TryGetValue(season, out var sha) || !File.Exists(SeasonFile(ws, season))) return null;
        return Install.OverlayFile.FromFile(Face2004Viv, SeasonFile(ws, season), sha, $"legacy:faces {season}");
    }

    /// <summary>
    /// Writes a face2004.viv per season. <paramref name="seasons"/>: season → roster database in NHL 2004's
    /// format and the order in which the sources are tried for it. Returns the number of players with a new
    /// head over all seasons (each counted once).
    /// </summary>
    public static int Run(Install.Workspace ws, IReadOnlyList<Source> sources,
                          IReadOnlyList<(string Season, byte[] Tdb, string[] Prefer)> seasons, IProgress<string>? log)
    {
        var dir = Dir(ws);
        if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true);
        if (sources.Count == 0) return 0;
        Directory.CreateDirectory(dir);

        using var base04 = VivArchive.Open(Path.Combine(ws.BaseDir, Face2004Viv));
        var names04 = base04.Entries.ToDictionary(e => e.Name, StringComparer.OrdinalIgnoreCase);
        var template = RefPack.Unwrap(base04.Read(names04[$"FACE{Template:D4}.viv"]));
        var games = sources.ToDictionary(s => s.Game, s => (Faces: Faces(s.FacesViv), Players: Players(s.Tdb)));
        var converted = new Dictionary<(string, int), Bgra32>();   // (game, its ART_) → face in NHL 2004's layout
        var list = new Dictionary<string, string>();
        var everyone = new HashSet<(string, string)>();

        foreach (var (season, tdb, prefer) in seasons)
        {
            var roster = Players(tdb);
            var byArt = roster.GroupBy(p => p.Value).ToDictionary(g => g.Key, g => g.Count());
            var added = new List<BigfItem>();
            foreach (var (name, art) in roster.OrderBy(p => p.Value))
            {
                if (byArt[art] > 1 || names04.ContainsKey($"FACE{art:D4}.viv")) continue;
                foreach (var game in prefer)
                {
                    if (!games.TryGetValue(game, out var g) || !g.Players.TryGetValue(name, out var srcArt)
                        || !g.Faces.TryGetValue(srcArt, out var bank)) continue;
                    if (!converted.TryGetValue((game, srcArt), out var face))
                        converted[(game, srcArt)] = face = Warp(bank);
                    added.Add(BigfItem.Of($"FACE{art:D4}.viv", Head(template, art, face)));
                    everyone.Add(name);
                    break;
                }
            }
            if (added.Count == 0) continue;

            var items = new List<BigfItem>();
            foreach (var e in base04.Entries)
            {
                var entry = e;
                items.Add(new BigfItem(e.Name, e.Size, s => base04.CopyTo(entry, s)));
            }
            items.AddRange(added);
            items.Sort((x, y) => StringComparer.OrdinalIgnoreCase.Compare(x.Name, y.Name));
            var path = SeasonFile(ws, season);
            using (var fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20))
                BigfWriter.Write(fs, items);
            using (var fs = File.OpenRead(path)) list[season] = Convert.ToHexStringLower(SHA256.HashData(fs));
            log?.Report(UiText.T($"  {season}: {added.Count} Gesichter", $"  {season}: {added.Count} faces"));
        }
        File.WriteAllText(ListPath(ws), JsonSerializer.Serialize(list));
        return everyone.Count;
    }

    /// <summary>The template head with the symbol names of <paramref name="art"/> and <paramref name="face"/> as texture.</summary>
    private static byte[] Head(byte[] template, int art, Bgra32 face)
    {
        byte[] from = Encoding.ASCII.GetBytes($"FACE{Template:D4}"), to = Encoding.ASCII.GetBytes($"FACE{art:D4}");
        var items = new List<BigfItem>();
        foreach (var e in VivArchive.Parse(template))
        {
            var blob = RefPack.Unwrap(template.AsSpan((int)e.Offset, (int)e.Size).ToArray());
            string name;
            if (e.Name.EndsWith(".fsh", StringComparison.OrdinalIgnoreCase))
            {
                blob = Fsh.Resized(blob, 0, face);   // at the face's size (HD: 256)
                name = $"L{art}.fsh";
            }
            else
            {
                Replace(blob, from, to);
                name = e.Name.Replace($"FACE{Template:D4}", $"FACE{art:D4}", StringComparison.OrdinalIgnoreCase);
            }
            items.Add(BigfItem.Of(name, RefPack.Store(blob)));
        }
        return BigfWriter.ToBytes(items, align: 128);
    }

    private static void Replace(byte[] data, byte[] from, byte[] to)
    {
        for (int i = data.AsSpan().IndexOf(from); i >= 0;)
        {
            to.CopyTo(data, i);
            int next = data.AsSpan(i + from.Length).IndexOf(from);
            i = next < 0 ? -1 : i + from.Length + next;
        }
    }

    // ---- the face texture of NHL 06/07 on NHL 2004's layout (tools\scripts\face07to04.py)

    /// <summary>(x, y) on NHL 2004's face (128) → (x, y) on the mean NHL 06/07 face (256). Border anchors stay.</summary>
    private static readonly (double, double, double, double)[] Fixed =
    [
        (0, 0, 0, 0), (64, 0, 128, 0), (128, 0, 256, 0),
        (0, 128, 0, 218), (64, 128, 128, 218), (128, 128, 256, 218),
        (0, 64, 0, 108), (128, 64, 256, 108),
    ];

    /// <summary>Face landmarks; they follow each face's own vertical shift and scale.</summary>
    private static readonly (double, double, double, double)[] Moving =
    [
        (64, 15, 128, 43),                          // hairline
        (64, 50, 128, 82),                          // between the brows
        (48.5, 58, 95, 100), (79.5, 58, 160, 100),  // eyes
        (64, 75, 128, 133),                         // under the nose
        (64, 91, 128, 155),                         // mouth
        (52, 91, 106, 155), (76, 91, 150, 155),     // mouth corners
        (64, 113, 128, 190),                        // chin
        (25, 70, 45, 112), (103, 70, 211, 112),     // ears
        (32, 40, 68, 64), (96, 40, 188, 64),        // temples
        (30, 92, 45, 150), (98, 92, 211, 150),      // below the ears
    ];

    /// <summary>
    /// Top of the upper and bottom of the lower lip: NHL 2004's lips are thin (rows 88-95), NHL 06/07's
    /// about 7 units above and 8 below the mouth line; mapped a little tighter than the rest of the
    /// face, so the full 06/07 lips do not spread over the upper lip and chin of NHL 2004's head.
    /// </summary>
    private static readonly (double X, double Y, double Below)[] Lips = [(64, 87, -7), (64, 96, 8)];

    private static readonly (double X, double Y)[] Eyes04 = [(48.5, 58), (79.5, 58)];
    private static readonly (int X, int Y)[] Eyeballs = [(20, 245), (57, 245)];   // iris centres of the sprites
    private const double Centre = 125, MeanEye = 100, MeanNose = 132;

    /// <summary>A 256×256 NHL 06/07 face → NHL 2004's layout at <see cref="HdSize"/> (its coordinates: 128 units).</summary>
    internal static Bgra32 Warp(Bgra32 src)
    {
        if (src.Width != 256 || src.Height != 256) src = Imaging.Picture.Resize(src, 256, 256);
        var (dy, s, mouth) = ShiftScale(src);
        var pairs = Fixed.Concat(Moving.Select(m => (m.Item1, m.Item2, m.Item3, Centre + (m.Item4 - Centre) * s + dy)))
                         .Select(p => p.Item2 == 91 ? (p.Item1, p.Item2, p.Item3, (double)mouth) : p)
                         .Concat(Lips.Select(l => (l.X, l.Y, 128.0, mouth + l.Below * s)))
                         .ToArray();
        var tps = Spline(pairs);

        const int Size = 128, Ss = 4, N = Size * Ss;
        var big = new float[N * N * 3];
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++)
            {
                var (sx, sy) = tps((x + 0.5) / Ss, (y + 0.5) / Ss);
                Sample(src, sx, sy, big, (y * N + x) * 3);
            }
        foreach (var ((ex, ey), (bx, by)) in Eyes04.Zip(Eyeballs))
        {
            // The eyeball sprite (28 units of 07 = 14 of 2004) under a soft almond: 4.6 × 1.8 units.
            const double HalfW = 4.6, HalfH = 1.8, Soft = 0.6;
            int r = 7 * Ss;
            var tmp = new float[3];
            for (int y = -r; y < r; y++)
                for (int x = -r; x < r; x++)
                {
                    int px = (int)(ex * Ss) + x, py = (int)(ey * Ss) + y;
                    if (px < 0 || py < 0 || px >= N || py >= N) continue;
                    double u = (x + 0.5) / Ss, v = (y + 0.5) / Ss;
                    double d = Math.Sqrt(u * u / (HalfW * HalfW) + v * v / (HalfH * HalfH));   // 1 on the rim
                    double a = Math.Clamp((1 - d) * HalfH / Soft + 0.5, 0, 1);
                    if (a <= 0) continue;
                    Sample(src, bx + u * 2, by + v * 2, tmp, 0);
                    int o = (py * N + px) * 3;
                    for (int k = 0; k < 3; k++) big[o + k] = (float)(big[o + k] * (1 - a) + tmp[k] * a);
                }
        }
        // 128 (NHL 2004's size, where the mouth is closed) and the HD size, both box-filtered from N
        var output = Box(big, N, Size);
        var hd = Box(big, N, HdSize);
        var before = (byte[])output.Clone();
        CloseMouth(output, Size);
        // the closed mouth into the HD face: the pixels it changed, sampled up from the 128 picture
        int up = HdSize / Size;
        for (int y = 0; y < HdSize; y++)
            for (int x = 0; x < HdSize; x++)
            {
                int i128 = ((y / up) * Size + x / up) * 4;
                if (output[i128] == before[i128] && output[i128 + 1] == before[i128 + 1] && output[i128 + 2] == before[i128 + 2]) continue;
                double sx = Math.Clamp((x + 0.5) / up - 0.5, 0, Size - 1), sy = Math.Clamp((y + 0.5) / up - 0.5, 0, Size - 1);
                int x0 = (int)sx, y0 = (int)sy, x1 = Math.Min(x0 + 1, Size - 1), y1 = Math.Min(y0 + 1, Size - 1);
                double fx = sx - x0, fy = sy - y0;
                for (int c = 0; c < 3; c++)
                {
                    double v = (output[(y0 * Size + x0) * 4 + c] * (1 - fx) + output[(y0 * Size + x1) * 4 + c] * fx) * (1 - fy)
                             + (output[(y1 * Size + x0) * 4 + c] * (1 - fx) + output[(y1 * Size + x1) * 4 + c] * fx) * fy;
                    hd[(y * HdSize + x) * 4 + c] = (byte)Math.Round(v);
                }
            }
        return new Bgra32(HdSize, HdSize, hd);
    }

    /// <summary>Twice NHL 2004's face texture: NHL 2004 takes the larger picture (in game, 30.12.2026); 06/07's own are 256 too.</summary>
    internal const int HdSize = 256;

    private static byte[] Box(float[] big, int n, int size)
    {
        int ss = n / size;
        var output = new byte[size * size * 4];
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                for (int k = 0; k < 3; k++)
                {
                    float sum = 0;
                    for (int j = 0; j < ss; j++)
                        for (int i = 0; i < ss; i++) sum += big[((y * ss + j) * n + x * ss + i) * 3 + k];
                    output[(y * size + x) * 4 + k] = (byte)Math.Clamp(Math.Round(sum / (ss * ss)), 0, 255);
                }
                output[(y * size + x) * 4 + 3] = 255;
            }
        return output;
    }

    /// <summary>
    /// Many NHL 06/07 faces have an open mouth: the hole shows their separate teeth model, which NHL 2004's
    /// heads do not have, so it stayed black ("black lips", Ryan Malone; about one new face in six).
    /// The hole (pixels far darker than the face, connected to the mouth centre) gets the colour of the
    /// lips around it and a slightly darker line in its middle: a closed mouth as on NHL 2004's faces.
    /// </summary>
    internal static int CloseMouth(byte[] px, int size)
    {
        const int Cx = 64, Cy = 91, X0 = 44, X1 = 84, Y0 = 80, Y1 = 104;
        double Lum(int x, int y) { int o = (y * size + x) * 4; return (px[o] + px[o + 1] + px[o + 2]) / 3.0; }
        // the face's brightness: cheeks and chin beside and below the mouth
        var skin = new List<double>();
        for (int y = 76; y < 110; y++)
            for (int x = 36; x < 92; x++)
                if (x < 48 || x > 80 || y > 100) skin.Add(Lum(x, y));
        skin.Sort();
        double limit = Math.Min(70, skin[skin.Count / 2] * 0.45);
        var dark = new bool[size * size];
        for (int y = Y0; y < Y1; y++)
            for (int x = X0; x < X1; x++) dark[y * size + x] = Lum(x, y) < limit;
        // the hole: dark pixels connected to the mouth centre (a dark seed within 6 px of it)
        var hole = new bool[size * size];
        var queue = new Queue<int>();
        for (int y = Cy - 6; y <= Cy + 6; y++)
            for (int x = Cx - 6; x <= Cx + 6; x++)
                if (dark[y * size + x] && !hole[y * size + x]) { hole[y * size + x] = true; queue.Enqueue(y * size + x); }
        while (queue.Count > 0)
        {
            int i = queue.Dequeue(), x = i % size, y = i / size;
            foreach (var (dx, dy) in new[] { (1, 0), (-1, 0), (0, 1), (0, -1) })
            {
                int j = (y + dy) * size + x + dx;
                if (x + dx >= X0 && x + dx < X1 && y + dy >= Y0 && y + dy < Y1 && dark[j] && !hole[j]) { hole[j] = true; queue.Enqueue(j); }
            }
        }
        int count = hole.Count(h => h);
        if (count < 6) return 0;
        // its shaded rim: grow into neighbours still clearly darker than the face (two steps)
        double soft = skin[skin.Count / 2] * 0.72;
        for (int step = 0; step < 2; step++)
        {
            var grow = new List<int>();
            for (int y = Y0; y < Y1; y++)
                for (int x = X0; x < X1; x++)
                {
                    int i = y * size + x;
                    if (hole[i] || Lum(x, y) >= soft) continue;
                    if (hole[i - 1] || hole[i + 1] || hole[i - size] || hole[i + size]) grow.Add(i);
                }
            foreach (var i in grow) { hole[i] = true; dark[i] = true; }
        }
        count = hole.Count(h => h);
        bool Near(bool[] mask, int x, int y, int r)
        {
            for (int v = -r; v <= r; v++)
                for (int u = -r; u <= r; u++)
                {
                    int xx = x + u, yy = y + v;
                    if (xx >= 0 && yy >= 0 && xx < size && yy < size && mask[yy * size + xx]) return true;
                }
            return false;
        }
        // the lips: a rim of 2..3 px around the hole that is not dark itself
        double b = 0, g = 0, r = 0; int n = 0;
        for (int y = Y0 - 4; y < Y1 + 4; y++)
            for (int x = X0 - 4; x < X1 + 4; x++)
            {
                int i = y * size + x;
                if (hole[i] || dark[i] || Near(hole, x, y, 1) || !Near(hole, x, y, 3)) continue;
                b += px[i * 4]; g += px[i * 4 + 1]; r += px[i * 4 + 2]; n++;
            }
        if (n == 0) return 0;
        b /= n; g /= n; r /= n;
        // per column: the hole's rows; the middle one becomes the line between the lips
        for (int x = X0; x < X1; x++)
        {
            int top = -1, bottom = -1;
            for (int y = Y0; y < Y1; y++)
                if (hole[y * size + x]) { if (top < 0) top = y; bottom = y; }
            if (top < 0) continue;
            double mid = (top + bottom) / 2.0;
            for (int y = top; y <= bottom; y++)
            {
                int i = y * size + x;
                if (!hole[i]) continue;
                double shade = 1 - 0.28 * Math.Max(0, 1 - Math.Abs(y - mid) / 1.2);
                px[i * 4] = (byte)Math.Clamp(b * shade, 0, 255);
                px[i * 4 + 1] = (byte)Math.Clamp(g * shade, 0, 255);
                px[i * 4 + 2] = (byte)Math.Clamp(r * shade, 0, 255);
            }
        }
        // soften the rim: pixels next to the filled hole blend halfway towards the lip colour
        var rim = new List<int>();
        for (int y = Y0 - 1; y <= Y1; y++)
            for (int x = X0 - 1; x <= X1; x++)
                if (!hole[y * size + x] && Near(hole, x, y, 1)) rim.Add(y * size + x);
        foreach (var i in rim)
        {
            px[i * 4] = (byte)((px[i * 4] + b) / 2);
            px[i * 4 + 1] = (byte)((px[i * 4 + 1] + g) / 2);
            px[i * 4 + 2] = (byte)((px[i * 4 + 2] + r) / 2);
        }
        return count;
    }

    /// <summary>Bilinear sample (B, G, R) of <paramref name="img"/> at a pixel position, into dst[o..o+3].</summary>
    private static void Sample(Bgra32 img, double x, double y, float[] dst, int o)
    {
        x = Math.Clamp(x - 0.5, 0, img.Width - 1.001);
        y = Math.Clamp(y - 0.5, 0, img.Height - 1.001);
        int x0 = (int)x, y0 = (int)y;
        double fx = x - x0, fy = y - y0;
        var p = img.Pixels;
        int w = img.Width, a = (y0 * w + x0) * 4, b = a + 4, c = a + w * 4, d = c + 4;
        for (int k = 0; k < 3; k++)
            dst[o + k] = (float)(p[a + k] * (1 - fx) * (1 - fy) + p[b + k] * fx * (1 - fy) + p[c + k] * (1 - fx) * fy + p[d + k] * fx * fy);
    }

    /// <summary>Thin-plate spline through (x, y) → (u, v) pairs.</summary>
    private static Func<double, double, (double, double)> Spline((double X, double Y, double U, double V)[] pairs)
    {
        int n = pairs.Length, m = n + 3;
        static double U(double r2) => r2 <= 0 ? 0 : r2 * Math.Log(r2);
        var a = new double[m, m + 2];
        for (int i = 0; i < n; i++)
        {
            for (int j = 0; j < n; j++)
                a[i, j] = U(Sq(pairs[i].X - pairs[j].X) + Sq(pairs[i].Y - pairs[j].Y));
            a[i, n] = a[n, i] = 1;
            a[i, n + 1] = a[n + 1, i] = pairs[i].X;
            a[i, n + 2] = a[n + 2, i] = pairs[i].Y;
            a[i, m] = pairs[i].U;
            a[i, m + 1] = pairs[i].V;
        }
        // Gauss-Jordan with partial pivoting, two right-hand sides.
        for (int col = 0; col < m; col++)
        {
            int piv = col;
            for (int r = col + 1; r < m; r++) if (Math.Abs(a[r, col]) > Math.Abs(a[piv, col])) piv = r;
            for (int k = 0; k < m + 2; k++) (a[col, k], a[piv, k]) = (a[piv, k], a[col, k]);
            double div = a[col, col];
            for (int k = 0; k < m + 2; k++) a[col, k] /= div;
            for (int r = 0; r < m; r++)
            {
                if (r == col || a[r, col] == 0) continue;
                double f = a[r, col];
                for (int k = 0; k < m + 2; k++) a[r, k] -= f * a[col, k];
            }
        }
        var wu = new double[m];
        var wv = new double[m];
        for (int i = 0; i < m; i++) { wu[i] = a[i, m]; wv[i] = a[i, m + 1]; }
        return (x, y) =>
        {
            double u = wu[n] + wu[n + 1] * x + wu[n + 2] * y, v = wv[n] + wv[n + 1] * x + wv[n + 2] * y;
            for (int i = 0; i < n; i++)
            {
                double k = U(Sq(x - pairs[i].X) + Sq(y - pairs[i].Y));
                u += wu[i] * k;
                v += wv[i] * k;
            }
            return (u, v);
        };
    }

    private static double Sq(double v) => v * v;

    /// <summary>
    /// Vertical shift and scale of a face against the mean, from its eye row (the closed lids are the
    /// darkest rows at x 85-105 and 150-170) and nose row (the nostrils, 20-45 below, at x 116-140).
    /// Mouth: the row of the line between the lips, the darkest horizontal line 10-40 below the nostrils
    /// (median over x 108-147, so stubble and nostrils do not count). The mouth sits at different heights
    /// below the nose (Crosby: 18 units, the mean 23); placed by the eyes and nose alone, his lips landed
    /// on NHL 2004's upper lip.
    /// </summary>
    private static (double Dy, double Scale, int Mouth) ShiftScale(Bgra32 img)
    {
        double Luma(int x, int y)
        {
            int i = (y * img.Width + x) * 4;
            return 0.114 * img.Pixels[i] + 0.587 * img.Pixels[i + 1] + 0.299 * img.Pixels[i + 2];
        }
        double Darkest(int y, int x0, int x1, int count) =>
            Enumerable.Range(x0, x1 - x0).Select(x => Luma(x, y)).Order().Take(count).Average();
        int Row(int y0, int y1, Func<int, double> value)
        {
            var v = Enumerable.Range(y0, y1 - y0).Select(value).ToArray();
            int best = y0;
            double low = double.MaxValue;
            for (int i = 0; i < v.Length; i++)
            {
                double m = (v[Math.Max(0, i - 1)] + v[i] + v[Math.Min(v.Length - 1, i + 1)]) / 3;
                if (m < low) { low = m; best = y0 + i; }
            }
            return best;
        }
        int eye = Row(55, 150, y => (Darkest(y, 85, 106, 4) + Darkest(y, 150, 171, 4)) / 2);
        int nose = Row(eye + 20, Math.Min(eye + 46, 215), y => Darkest(y, 116, 141, 5));
        double Brightness(int x, int y) { int i = (y * img.Width + x) * 4; return (img.Pixels[i] + img.Pixels[i + 1] + img.Pixels[i + 2]) / 3.0; }
        int mouth = nose + 23;
        double line = double.MinValue;
        var ridge = new double[40];
        for (int y = nose + 10; y <= Math.Min(nose + 40, img.Height - 5); y++)
        {
            for (int x = 108; x < 148; x++) ridge[x - 108] = (Brightness(x, y - 4) + Brightness(x, y + 4)) / 2 - Brightness(x, y);
            Array.Sort(ridge);
            double m = (ridge[19] + ridge[20]) / 2;
            if (m > line) { line = m; mouth = y; }
        }
        eye = Math.Clamp(eye, 78, 106);
        double s = Math.Clamp((nose - eye) / (MeanNose - MeanEye), 0.9, 1.15);
        double dy = eye - (Centre + (MeanEye - Centre) * s);
        // No clear line (a faint mouth): where eyes and nose put it.
        if (line < 4) mouth = (int)Math.Round(Centre + (155 - Centre) * s + dy);
        return (dy, s, mouth);
    }

    /// <summary>Dev tool: the converted texture of the faces <paramref name="arts"/> of an NHL 06/07 faces.viv as PNG.</summary>
    public static IEnumerable<(int Art, byte[] Png)> Preview(byte[] facesViv, IEnumerable<int> arts)
    {
        var faces = Faces(facesViv);
        foreach (var art in arts)
            if (faces.TryGetValue(art, out var face)) yield return (art, Imaging.Picture.SavePng(Warp(face)));
    }

    // ---- sources

    /// <summary>FACEnnnn.fsh of faces.viv by nnnn, decoded, without pictures used for several players.</summary>
    private static Dictionary<int, Bgra32> Faces(byte[] viv)
    {
        var found = new List<(int Art, Bgra32 Img, string Hash)>();
        foreach (var e in VivArchive.Parse(viv))
        {
            if (e.Name.Length != 12 || !e.Name.StartsWith("FACE", StringComparison.OrdinalIgnoreCase)
                || !e.Name.EndsWith(".fsh", StringComparison.OrdinalIgnoreCase) || !int.TryParse(e.Name.AsSpan(4, 4), out var art)) continue;
            var bank = RefPack.Unwrap(viv.AsSpan((int)e.Offset, (int)e.Size).ToArray());
            List<FshEntry> entries;
            try { entries = Fsh.Entries(bank); } catch (InvalidDataException) { continue; }
            if (entries.Count == 0) continue;
            var img = Fsh.Decode(bank, entries[0]);
            if (img.Width != 256 || img.Height != 256) continue;
            found.Add((art, img, Convert.ToHexString(SHA256.HashData(img.Pixels))));
        }
        var uses = found.CountBy(f => f.Hash).ToDictionary(c => c.Key, c => c.Value);
        return found.Where(f => uses[f.Hash] == 1).ToDictionary(f => f.Art, f => f.Img);
    }

    /// <summary>Players of a roster database by name → ART_.</summary>
    private static Dictionary<(string, string), int> Players(byte[] tdb)
    {
        var result = new Dictionary<(string, string), int>();
        var db = Tdb.Read(tdb, "SPBT", "DPBT");
        foreach (var r in db.Values.SelectMany(t => t.Records).Where(r => !((string)r["LNME"]).Contains("PlaceHolder")))
            result.TryAdd((((string)r["FNME"]).ToLowerInvariant(), ((string)r["LNME"]).ToLowerInvariant()), (int)(long)r["ART_"]);
        return result;
    }
}
