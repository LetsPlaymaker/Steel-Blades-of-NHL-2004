using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text.Json;
using SteelBlades.Core.Archives;
using SteelBlades.Core.Imaging;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// Team logos as they were in the picked season. Between NHL 2004 (2003/04) and NHL 07 (2006/07) only
/// Anaheim's changed in a game we have: the "Mighty Ducks" became the "Anaheim Ducks" in 2006 (Buffalo's
/// new logo of 2006 is in none of them; NHL 07 still shows the old one). NHL 07 has the new logo, cut
/// out, in fe\tlogoapt.viv (LOGO_LRG_ANA.big → LOGO_LRG_ANA.fsh, 128×128 with alpha); NHL 2004 shows a
/// team's logo
/// - on the ice and in the arena: gamedata\arena.viv → team_NN.viv (NN = the team's ART_): centre ice
///   (ilogo, the ring with the arena's name stays), the badge (logo), the spotlight (spot), the puck
///   (PUKT, PUKB) and the board plaque (plaq);
/// - in the menus: fe\nhl\images2\logos\logoNN / pogNN / miniNN / draftNN.gif (tile with an ice
///   background, a faint copy of the logo and a strip in the team colour with the city).
/// Each is rebuilt from NHL 2004's own picture, with only the logo (and the strip colour) changed.
/// Prototype and pictures: tools\scripts\logo_proto.py, docs\10-nachfolger-import.md.
/// </summary>
public static class LogoImport
{
    public sealed record Change(string Season, string Abbr, int Art, string FullName, string ShortName, (byte R, byte G, byte B) Strip);

    /// <summary>The logo changes the sources cover, by season.</summary>
    public static readonly Change[] Changes =
    [
        new(LegacyImport.Rosters.Nhl07, "ANA", 0, "Anaheim Ducks", "Anaheim", (8, 8, 8)),
    ];

    private const string ArenaViv = @"gamedata\arena.viv";
    private const string FeLogos = @"fe\nhl\images2\logos";

    private static string Dir(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "logos");
    private static string ListPath(Install.Workspace ws) => Path.Combine(Dir(ws), "logos.json");

    /// <summary>The changed files of the picked season.</summary>
    public static IEnumerable<Install.OverlayFile> Overlay(Install.Workspace ws, string season)
    {
        Dictionary<string, Dictionary<string, string>>? list;
        try { list = File.Exists(ListPath(ws)) ? JsonSerializer.Deserialize<Dictionary<string, Dictionary<string, string>>>(File.ReadAllText(ListPath(ws))) : null; }
        catch (JsonException) { yield break; }
        if (list is null || !list.TryGetValue(season, out var files)) yield break;
        foreach (var (gamePath, sha) in files)
        {
            var file = Path.Combine(Dir(ws), season, gamePath);
            if (File.Exists(file)) yield return Install.OverlayFile.FromFile(gamePath, file, sha, $"legacy:logos {season}");
        }
    }

    /// <summary>Team names of the season (STEA.FNME / SNME) where they changed with the logo.</summary>
    public static byte[] RenameTeams(byte[] tdb, string season)
    {
        var changes = Changes.Where(c => c.Season == season).ToList();
        if (changes.Count == 0) return tdb;
        var db = Data.TdbFile.Parse(tdb);
        var stea = db["STEA"];
        var fields = stea.Fields.ToDictionary(f => f.Name);
        var records = stea.Records.ToList();
        for (int i = 0; i < records.Count; i++)
        {
            var abbr = ((string)stea.Get(records[i], fields["ABBR"])).Trim();
            if (changes.FirstOrDefault(c => c.Abbr == abbr) is not { } c) continue;
            var row = stea.Fields.ToDictionary(f => f.Name, f => stea.Get(records[i], f));
            row["FNME"] = c.FullName;
            row["SNME"] = c.ShortName;
            records[i] = stea.Make(row);
        }
        stea.Records = records;
        return db.ToBytes();
    }

    /// <summary>Builds the changed files per season. <paramref name="tlogoapt"/>: NHL 07's fe\tlogoapt.viv.</summary>
    public static int Run(Install.Workspace ws, byte[]? tlogoapt, IReadOnlyCollection<string> seasons, IProgress<string>? log)
    {
        var dir = Dir(ws);
        if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true);
        if (tlogoapt is null) return 0;
        Directory.CreateDirectory(dir);
        var apt = VivArchive.Parse(tlogoapt);
        var list = new Dictionary<string, Dictionary<string, string>>();
        int teams = 0;
        foreach (var group in Changes.Where(c => seasons.Contains(c.Season)).GroupBy(c => c.Season))
        {
            var files = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
            var arena = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);   // team_NN.viv → new bytes
            using var arena04 = VivArchive.Open(Path.Combine(ws.BaseDir, ArenaViv));
            foreach (var c in group)
            {
                if (Logo(tlogoapt, apt, c.Abbr) is not { } logo) continue;
                var name = $"team_{c.Art:D2}.viv";
                if (arena04.Entries.FirstOrDefault(e => e.Name.Equals(name, StringComparison.OrdinalIgnoreCase)) is { } te)
                    arena[name] = ArenaTeam(arena04.Read(te), logo);
                foreach (var kind in new[] { "logo", "pog", "mini", "draft" })
                {
                    var path = Path.Combine(FeLogos, $"{kind}{c.Art:D2}.gif");
                    var src = Path.Combine(ws.BaseDir, path);
                    if (File.Exists(src)) files[path] = Gif.Encode(MenuLogo(kind, Picture.Load(File.ReadAllBytes(src)), logo, c.Strip));
                }
                teams++;
                log?.Report(UiText.T($"  {group.Key}: Logo {c.Abbr} ({c.FullName})", $"  {group.Key}: logo {c.Abbr} ({c.FullName})"));
            }
            if (arena.Count > 0)
            {
                var items = arena04.Entries.Select(e => arena.TryGetValue(e.Name, out var b)
                    ? BigfItem.Of(e.Name, b)
                    : new BigfItem(e.Name, e.Size, s => arena04.CopyTo(e, s))).ToList();
                var path = Path.Combine(dir, group.Key, ArenaViv);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                using (var fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20))
                    BigfWriter.Write(fs, items);
                files[ArenaViv] = [];
            }
            var shas = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            foreach (var (gamePath, bytes) in files)
            {
                var path = Path.Combine(dir, group.Key, gamePath);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                if (bytes.Length > 0) File.WriteAllBytes(path, bytes);
                using var fs = File.OpenRead(path);
                shas[gamePath] = Convert.ToHexStringLower(SHA256.HashData(fs));
            }
            if (shas.Count > 0) list[group.Key] = shas;
        }
        File.WriteAllText(ListPath(ws), JsonSerializer.Serialize(list));
        return teams;
    }

    /// <summary>NHL 07's large logo of a team (LOGO_LRG_xxx.big → .fsh), trimmed to its opaque pixels.</summary>
    private static Bgra32? Logo(byte[] tlogoapt, List<VivEntry> apt, string abbr)
    {
        var entry = apt.FirstOrDefault(e => e.Name.Equals($"LOGO_LRG_{abbr}.big", StringComparison.OrdinalIgnoreCase));
        if (entry is null) return null;
        var big = RefPack.Unwrap(tlogoapt.AsSpan((int)entry.Offset, (int)entry.Size).ToArray());
        var inner = VivArchive.Parse(big).FirstOrDefault(e => e.Name.EndsWith(".fsh", StringComparison.OrdinalIgnoreCase));
        if (inner is null) return null;
        var fsh = RefPack.Unwrap(big.AsSpan((int)inner.Offset, (int)inner.Size).ToArray());
        var first = Fsh.Entries(fsh).FirstOrDefault();
        return first is null ? null : Trim(Fsh.Decode(fsh, first));
    }

    // ---- arena ---------------------------------------------------------------------------------------

    private static byte[] ArenaTeam(byte[] teamViv, Bgra32 logo)
    {
        var entries = VivArchive.Parse(teamViv);
        var items = new List<BigfItem>();
        foreach (var e in entries)
        {
            var raw = teamViv.AsSpan((int)e.Offset, (int)e.Size).ToArray();
            var lower = e.Name.ToLowerInvariant();
            if (lower.EndsWith(".fsh") && (lower.StartsWith("ilogo_") || lower.StartsWith("logo_") || lower.StartsWith("spot_")
                                           || lower.StartsWith("puck_") || lower.StartsWith("plaq_")))
                raw = RefPack.Store(ReplaceTextures(RefPack.Unwrap(raw), logo));
            items.Add(BigfItem.Of(e.Name, raw));
        }
        return BigfWriter.ToBytes(items);
    }

    /// <summary>The bank with each known texture redrawn; header, size, format and mip count stay.</summary>
    private static byte[] ReplaceTextures(byte[] bank, Bgra32 logo)
    {
        var output = (byte[])bank.Clone();
        foreach (var entry in Fsh.Entries(bank))
        {
            int off = entry.Offset, code = bank[off];
            if (code is not (0x60 or 0x61)) continue;
            var img = Fsh.Decode(bank, entry);
            Bgra32? redrawn = entry.Name switch
            {
                "L256" => CentreIce(img, logo),
                "LOGO" => Disc(img, logo, img.Width * 27 / 64, 0.95),
                "SPOT" => Disc(img, logo, img.Width * 31 / 64, 0.95),
                "PUKT" or "PUKB" => Disc(img, logo, img.Width * 24 / 64, 0.92),
                "PLAQ" => Plaque(img, logo),
                _ => null,
            };
            if (redrawn is null) continue;
            int w = img.Width, h = img.Height, mips = bank[off + 15] >> 4;
            int want = 0;
            for (int l = 0, lw = w, lh = h; l <= mips; l++, lw = Math.Max(1, lw / 2), lh = Math.Max(1, lh / 2)) want += Dxt.Size(code, lw, lh);
            var pixels = Dxt.EncodeWithMips(redrawn, code, mips);
            if (pixels.Length != want) throw new InvalidDataException($"arena texture {entry.Name}: {pixels.Length} bytes, expected {want}.");
            pixels.CopyTo(output, off + 16);
        }
        return output;
    }

    /// <summary>Centre ice: the old logos inside the blue circle cleared (ring with the arena's name stays), the
    /// new one at the width it has on NHL 07's ice (0.91 of the circle's diameter).</summary>
    private static Bgra32 CentreIce(Bgra32 ice, Bgra32 logo)
    {
        var px = (byte[])ice.Pixels.Clone();
        int w = ice.Width, h = ice.Height;
        bool Blue(int i) => px[i] - px[i + 2] > 25 && px[i] - px[i + 1] > 25;
        // Circle through the blue pixels (least squares on x² + y² = 2ax + 2by + c).
        double sxx = 0, sxy = 0, sx = 0, syy = 0, sy = 0, n = 0, sxz = 0, syz = 0, sz = 0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (Blue((y * w + x) * 4))
                {
                    double z = x * x + y * y;
                    sxx += x * x; sxy += x * y; sx += x; syy += y * y; sy += y; n++; sxz += x * z; syz += y * z; sz += z;
                }
        if (n < 50) return ice;
        var (a, b, c) = Solve3([[2 * sxx, 2 * sxy, sx], [2 * sxy, 2 * syy, sy], [2 * sx, 2 * sy, n]], [sxz, syz, sz]);
        double r = Math.Sqrt(c + a * a + b * b);
        byte bb = px[0], bg = px[1], br = px[2];
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                int i = (y * w + x) * 4;
                if (Math.Sqrt((x - a) * (x - a) + (y - b) * (y - b)) < r + 1.5 && !Blue(i)) { px[i] = bb; px[i + 1] = bg; px[i + 2] = br; }
            }
        var res = new Bgra32(w, h, px);
        Over(res, Fit(logo, 2 * r * 0.91, 2 * r * 0.6), a, b);
        return res;
    }

    /// <summary>A round texture (badge, spotlight, puck): white inside radius <paramref name="rIn"/>, the logo on it.</summary>
    private static Bgra32 Disc(Bgra32 img, Bgra32 logo, int rIn, double scale)
    {
        var px = (byte[])img.Pixels.Clone();
        int w = img.Width, h = img.Height;
        double cx = (w - 1) / 2.0, cy = (h - 1) / 2.0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (Math.Sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)) < rIn)
                {
                    int i = (y * w + x) * 4;
                    px[i] = px[i + 1] = px[i + 2] = 255;
                }
        var res = new Bgra32(w, h, px);
        Over(res, Fit(logo, rIn * 2 * scale, rIn * 2 * scale), w / 2.0, h / 2.0);
        return res;
    }

    /// <summary>The board plaque: its background colour, the logo large in the middle and smaller at both ends.</summary>
    private static Bgra32 Plaque(Bgra32 img, Bgra32 logo)
    {
        var px = (byte[])img.Pixels.Clone();
        int w = img.Width, h = img.Height, m = 4;
        int s = (6 * w + w / 2) * 4;
        for (int y = m; y < h - m; y++)
            for (int x = m; x < w - m; x++)
            {
                int i = (y * w + x) * 4;
                px[i] = img.Pixels[s]; px[i + 1] = img.Pixels[s + 1]; px[i + 2] = img.Pixels[s + 2];
            }
        var res = new Bgra32(w, h, px);
        Over(res, Fit(logo, w * 0.43, h * 0.875), w / 2.0, h / 2.0);
        Over(res, Fit(logo, w * 0.215, h * 0.625), w * 0.125, h / 2.0);
        Over(res, Fit(logo, w * 0.215, h * 0.625), w * 0.875, h / 2.0);
        return res;
    }

    // ---- menus ---------------------------------------------------------------------------------------

    /// <summary>
    /// A menu logo: the frame (dark or white pixels at the edge) and transparency stay, the inside becomes
    /// plain ice with a faint copy of the logo, the logo with a soft shadow, and (logoNN) the strip in the new
    /// team colour with the city name kept. draftNN is the logo on white.
    /// </summary>
    private static Bgra32 MenuLogo(string kind, Bgra32 old, Bgra32 logo, (byte R, byte G, byte B) strip)
    {
        int w = old.Width, h = old.Height;
        if (kind == "draft")
        {
            var white = new Bgra32(w, h, Enumerable.Repeat((byte)255, w * h * 4).ToArray());
            Over(white, Fit(logo, w - 1, h - 1), w / 2.0, h / 2.0);
            return white;
        }
        var o = old.Pixels;
        bool Opaque(int x, int y) => x >= 0 && y >= 0 && x < w && y < h && o[(y * w + x) * 4 + 3] >= 128;
        var keep = new bool[w * h];
        var inside = new bool[w * h];
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                int i = y * w + x;
                if (!Opaque(x, y)) continue;
                bool border = x < 3 || y < 3 || x >= w - 3 || y >= h - 3;
                for (int dy = -3; dy <= 3 && !border; dy++)
                    for (int dx = -3; dx <= 3 && !border; dx++)
                        if (!Opaque(x + dx, y + dy)) border = true;
                int max = Math.Max(o[i * 4], Math.Max(o[i * 4 + 1], o[i * 4 + 2])), min = Math.Min(o[i * 4], Math.Min(o[i * 4 + 1], o[i * 4 + 2]));
                keep[i] = border && (max < 70 || min > 225);
                inside[i] = !keep[i];
            }
        var px = Ice(w, h);
        for (int i = 0; i < w * h; i++)
        {
            px[i * 4 + 3] = o[i * 4 + 3];
            if (keep[i]) for (int k = 0; k < 4; k++) px[i * 4 + k] = o[i * 4 + k];
        }
        int logoBottom = h;
        if (kind == "logo")
        {
            // The strip: rows of the lowest third that are team colour (saturated) over 60 % of the width, from its first to its last
            // coloured pixel; white text on it stays. (The old logo may reach into the lowest third, but not across.)
            int top = -1;
            for (int y = h * 2 / 3; y < h; y++)
            {
                int lo = -1, hi = -1, count = 0;
                for (int x = 0; x < w; x++)
                {
                    int i = (y * w + x) * 4;
                    int max = Math.Max(o[i], Math.Max(o[i + 1], o[i + 2])), min = Math.Min(o[i], Math.Min(o[i + 1], o[i + 2]));
                    if (Opaque(x, y) && max - min > 40) { if (lo < 0) lo = x; hi = x; count++; }
                }
                if (count < w * 6 / 10) continue;
                if (top < 0) top = y;
                for (int x = lo; x <= hi; x++)
                {
                    int j = y * w + x, i = j * 4;
                    if (!Opaque(x, y)) continue;
                    if (Math.Min(o[i], Math.Min(o[i + 1], o[i + 2])) > 150) { for (int k = 0; k < 4; k++) px[i + k] = o[i + k]; }
                    else { px[i] = strip.B; px[i + 1] = strip.G; px[i + 2] = strip.R; px[i + 3] = 255; }
                    keep[j] = true; inside[j] = false;
                }
            }
            if (top > 0) logoBottom = top;
        }
        var res = new Bgra32(w, h, px);
        double cx = w / 2.0, cy = logoBottom / 2.0;
        double bw = w - (kind == "mini" ? 8 : 14), bh = logoBottom - (kind == "logo" ? 10 : 8);
        if (kind != "mini")
        {
            Over(res, Fade(Fit(logo, bw * 1.5, bh * 1.5), 0.16), cx + 8, cy - 4, inside);
        }
        var fitted = Fit(logo, bw, bh);
        Over(res, Blur(Fade(Black(fitted), 0.45)), cx + 1.5, cy + 1.5);
        Over(res, fitted, cx, cy);
        return res;
    }

    /// <summary>Plain ice as on NHL 2004's tiles: bluish grey with soft mottling (fixed seed: the same every build).</summary>
    private static byte[] Ice(int w, int h)
    {
        var rng = new Random(7);
        var noise = new float[w * h];
        for (int i = 0; i < noise.Length; i++)
        {
            double u1 = 1 - rng.NextDouble(), u2 = rng.NextDouble();
            noise[i] = (float)(Math.Sqrt(-2 * Math.Log(u1)) * Math.Cos(2 * Math.PI * u2));
        }
        for (int pass = 0; pass < 3; pass++) noise = BoxBlur(noise, w, h, 2);
        float sd = (float)Math.Sqrt(noise.Average(v => v * v)) + 1e-6f;
        var px = new byte[w * h * 4];
        for (int i = 0; i < w * h; i++)
        {
            float m = noise[i] / sd * 6;
            px[i * 4] = (byte)Math.Clamp(216 + m, 0, 255);
            px[i * 4 + 1] = (byte)Math.Clamp(205 + m, 0, 255);
            px[i * 4 + 2] = (byte)Math.Clamp(198 + m, 0, 255);
            px[i * 4 + 3] = 255;
        }
        return px;
    }

    // ---- picture helpers -----------------------------------------------------------------------------

    private static Bgra32 Trim(Bgra32 img)
    {
        int x0 = img.Width, y0 = img.Height, x1 = -1, y1 = -1;
        for (int y = 0; y < img.Height; y++)
            for (int x = 0; x < img.Width; x++)
                if (img.Pixels[(y * img.Width + x) * 4 + 3] > 8) { x0 = Math.Min(x0, x); y0 = Math.Min(y0, y); x1 = Math.Max(x1, x); y1 = Math.Max(y1, y); }
        if (x1 < 0) return img;
        int w = x1 - x0 + 1, h = y1 - y0 + 1;
        var px = new byte[w * h * 4];
        for (int y = 0; y < h; y++) Array.Copy(img.Pixels, ((y0 + y) * img.Width + x0) * 4, px, y * w * 4, w * 4);
        return new Bgra32(w, h, px);
    }

    private static Bgra32 Fit(Bgra32 img, double w, double h)
    {
        double s = Math.Min(w / img.Width, h / img.Height);
        return Picture.Resize(img, Math.Max(1, (int)Math.Round(img.Width * s)), Math.Max(1, (int)Math.Round(img.Height * s)));
    }

    private static Bgra32 Fade(Bgra32 img, double alpha)
    {
        var px = (byte[])img.Pixels.Clone();
        for (int i = 3; i < px.Length; i += 4) px[i] = (byte)Math.Round(px[i] * alpha);
        return new Bgra32(img.Width, img.Height, px);
    }

    private static Bgra32 Black(Bgra32 img)
    {
        var px = (byte[])img.Pixels.Clone();
        for (int i = 0; i < px.Length; i += 4) px[i] = px[i + 1] = px[i + 2] = 0;
        return new Bgra32(img.Width, img.Height, px);
    }

    /// <summary>A soft shadow: alpha blurred with a 3×3 box, twice, on a picture two pixels larger each side.</summary>
    private static Bgra32 Blur(Bgra32 img)
    {
        int w = img.Width + 4, h = img.Height + 4;
        var a = new float[w * h];
        for (int y = 0; y < img.Height; y++)
            for (int x = 0; x < img.Width; x++) a[(y + 2) * w + x + 2] = img.Pixels[(y * img.Width + x) * 4 + 3];
        a = BoxBlur(BoxBlur(a, w, h, 1), w, h, 1);
        var px = new byte[w * h * 4];
        for (int i = 0; i < w * h; i++) px[i * 4 + 3] = (byte)Math.Clamp(a[i], 0, 255);
        return new Bgra32(w, h, px);
    }

    private static float[] BoxBlur(float[] v, int w, int h, int r)
    {
        var tmp = new float[v.Length];
        var res = new float[v.Length];
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                float s = 0; int n = 0;
                for (int d = -r; d <= r; d++) { int xx = x + d; if (xx >= 0 && xx < w) { s += v[y * w + xx]; n++; } }
                tmp[y * w + x] = s / n;
            }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                float s = 0; int n = 0;
                for (int d = -r; d <= r; d++) { int yy = y + d; if (yy >= 0 && yy < h) { s += tmp[yy * w + x]; n++; } }
                res[y * w + x] = s / n;
            }
        return res;
    }

    /// <summary>Draws <paramref name="src"/> centred at (cx, cy) over <paramref name="dst"/> (alpha blending; dst alpha kept),
    /// where <paramref name="only"/> allows it.</summary>
    private static void Over(Bgra32 dst, Bgra32 src, double cx, double cy, bool[]? only = null)
    {
        int ox = (int)Math.Round(cx - src.Width / 2.0), oy = (int)Math.Round(cy - src.Height / 2.0);
        for (int y = 0; y < src.Height; y++)
        {
            int dy = oy + y;
            if (dy < 0 || dy >= dst.Height) continue;
            for (int x = 0; x < src.Width; x++)
            {
                int dx = ox + x;
                if (dx < 0 || dx >= dst.Width || only is not null && !only[dy * dst.Width + dx]) continue;
                int s = (y * src.Width + x) * 4, d = (dy * dst.Width + dx) * 4;
                int a = src.Pixels[s + 3];
                if (a == 0) continue;
                for (int k = 0; k < 3; k++) dst.Pixels[d + k] = (byte)((src.Pixels[s + k] * a + dst.Pixels[d + k] * (255 - a) + 127) / 255);
            }
        }
    }

    private static (double, double, double) Solve3(double[][] m, double[] v)
    {
        double Det(double[][] a) =>
            a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
        double det = Det(m);
        double[][] With(int col) => [.. m.Select((row, r) => row.Select((x, c) => c == col ? v[r] : x).ToArray())];
        return (Det(With(0)) / det, Det(With(1)) / det, Det(With(2)) / det);
    }
}
