using System.Security.Cryptography;
using System.Text.Json;
using SteelBlades.Core.Archives;

namespace SteelBlades.Core.Legacy;

/// <summary>
/// HD ice from NHL 06/07 (launcher: "HD-Eis"). NHL 2004 draws the ice from small textures in
/// gamedata\arena.viv: the logos on the ice (common.viv → AD00…AD07, 64×64: EA SPORTS, NHL shield,
/// NHLPA), the scratches (icecomn.fsh → SCRH, 128×128) and each team's centre ice (team_NN.viv →
/// ilogo_NNN.fsh → L256, 256×256). NHL 2004 takes larger pictures in their place (checked in game:
/// a 1024×1024 L256). NHL 06/07 have the whole ice per team in gamedata\IceTxtrs.big (ICE_NNN.fsh,
/// 1024×1024, NNN = NHL 2004's team number; the centre ice art centred at (442, 395)).
///
/// What fits which season:
/// - centre ice: the arena names changed (Skyreach → Rexall, MCI → Verizon …), so only in the season of
///   the game it comes from: 2005/06 from NHL 06, 2006/07 from NHL 07 (else NHL 06);
/// - centre ice 2004/05 from NHL 2005 (disc 1, the same 1024×1024 layout; its pucks are 64×64 and stay);
/// - the NHL shield: the silver one of 2005 from 2005/06 on; the gold one before, from NHL 2005;
/// - EA SPORTS, NHLPA: every season. (Their scratches, IceCommon.fsh → SCR3, are an atlas with an empty
///   band: tiled like NHL 2004's SCRH it would leave stripes, so NHL 2004's stay.)
/// NHL 06/07 draw their ice paler (the art blended with the ice colour): the colours are scaled back
/// (<see cref="Fade"/>, measured on the darkest ink of all 30 teams: 109 in NHL 07, 71 in NHL 2004).
///
/// The import writes the replacement banks into legacy\ice; <see cref="Overlay"/> builds the season's
/// arena.viv from them as steelblades\hd\arena\gamedata\arena.viv. d3d8.dll (hdfiles.cpp) opens it in
/// place of the game's when the ini says [hd] arena=1: switching needs no profile rebuild.
/// </summary>
public static class IceImport
{
    public const string Group = "arena";
    public const string GamePath = @"steelblades\hd\arena\gamedata\arena.viv";
    private const string ArenaViv = @"gamedata\arena.viv";
    private const int Version = 3;  // 3: NHL 2005 (centre ice 2004/05, the gold shield); 2: pucks
    private const double Fade = (238.0 - 109) / (238 - 71);
    private const double CentreX = 442.4, CentreY = 394.9;   // centre ice in NHL 06/07's ICE_NNN

    /// <summary>Where a game draws centre ice in its ICE_NNN: centre, Pittsburgh's 15-foot circle, the red line through it, the fade.</summary>
    private sealed record Layout(double X, double Y, double Ring15, bool RedLine, double Fade);
    private static readonly Layout Layout0607 = new(CentreX, CentreY, 308.3, true, Fade);
    // NHL 2005: centre (405.5, 405.5), the circle r 276.1, no red line through it (ring fit over the 30 teams);
    // paler again: its darkest ink 0.79 of NHL 06's depth (team minima: 132 vs 98 of 239)
    private static readonly Layout Layout05 = new(405.5, 405.5, 276.1, false, Fade * 0.79);
    private const int LineX0 = 428, LineX1 = 456;            // their red line with its white edge, through the centre
    private const int LineGap = 4;                           // the ice this far beside it fills it
    private const int Teams = 30;
    // NHL 06/07's puck_NNN (128×256): a side strip on top, then the top face, then the bottom face (drawn
    // smaller); each face's outer edge is a faint ring (centre x, y, radius). NHL 2004's PUKT/PUKB: the face filling the picture.
    private static readonly (double X, double Y, double R) PuckTop = (63.5, 85.5, 58), PuckBottom = (63.5, 199.5, 52);

    private static string Dir(Install.Workspace ws) => Path.Combine(LegacyImport.Dir(ws), "ice");

    /// <summary>Whether the import found NHL 06/07 ice (the launcher's HD ice switch needs it).</summary>
    public static bool Imported(Install.Workspace ws) => File.Exists(Path.Combine(Dir(ws), "ice.json"));
    private static readonly string[] Old = ["common-old"], New = ["common-new"];

    /// <summary>Builds the replacement banks. <paramref name="ice06"/>, <paramref name="ice07"/>: gamedata\IceTxtrs.big of NHL 06 / 07.</summary>
    public static int Run(Install.Workspace ws, byte[]? ice06, byte[]? ice07, IReadOnlyCollection<string> seasons, IProgress<string>? log,
                          byte[]? ice05 = null)
    {
        var dir = Dir(ws);
        if (Directory.Exists(dir)) Directory.Delete(dir, recursive: true);
        var any = ice07 ?? ice06 ?? ice05;
        if (any is null) return 0;
        log?.Report(UiText.T("HD-Eis aus NHL 2005/06/07 wird erstellt …", "Building HD ice from NHL 2005/06/07 …"));
        Directory.CreateDirectory(dir);
        using var arena = VivArchive.Open(Path.Combine(ws.BaseDir, ArenaViv));
        var common = arena.Read(arena.Entries.First(e => e.Name.Equals("common.viv", StringComparison.OrdinalIgnoreCase)));
        var members = VivArchive.Parse(common).ToDictionary(e => e.Name, e => RefPack.Unwrap(common.AsSpan((int)e.Offset, (int)e.Size).ToArray()), StringComparer.OrdinalIgnoreCase);

        // the logos on the ice: from Pittsburgh's ice (the same on every team's)
        var rink0607 = ice07 ?? ice06;
        var rink = rink0607 is not null ? Unfade(Ice(rink0607, "ICE_023.fsh")) : null;
        var ea = rink is not null ? Cut(rink, 830, 630, 975, 742) : null;
        var nhlpa = rink is not null ? Cut(rink, 48, 790, 185, 1023) : null;
        var shield = rink is not null ? Cut(rink, 225, 835, 375, 1000) : null;
        // NHL 2005's ice: its own EA / NHLPA logos are the same; its shield the gold one NHL 2004 shows
        var oldShield = ice05 is not null ? Cut(Unfade(Ice(ice05, "ICE_023.fsh"), Layout05.Fade), 510, 840, 660, 1015) : null;
        foreach (var (folder, withShield) in new[] { ("common-old", oldShield), ("common-new", shield) })
        {
            var outDir = Path.Combine(dir, folder);
            Directory.CreateDirectory(outDir);
            foreach (var (name, logo) in new[] { ("AD00.fsh", ea), ("AD03.fsh", ea), ("AD04.fsh", ea), ("AD02.fsh", nhlpa), ("AD06.fsh", nhlpa), ("AD07.fsh", nhlpa),
                                                 ("AD01.fsh", withShield), ("AD05.fsh", withShield) })
            {
                if (logo is null || !members.TryGetValue(name, out var bank)) continue;
                var old = Fsh.Decode(bank, Fsh.Entries(bank)[0]);
                File.WriteAllBytes(Path.Combine(outDir, name), Fsh.Resized(bank, "AD01", OnBadge(old, logo, 4)));
            }
        }

        // centre ice of the seasons the games are from
        int teams = 0;
        foreach (var (season, src, layout) in new[] { (LegacyImport.Rosters.Nhl05, ice05, Layout05), (LegacyImport.Rosters.Nhl06, ice06, Layout0607),
                                                      (LegacyImport.Rosters.Nhl07, ice07 ?? ice06, Layout0607) })
        {
            if (src is null || !seasons.Contains(season)) continue;
            var outDir = Path.Combine(dir, season);
            Directory.CreateDirectory(outDir);
            for (int n = 0; n < Teams; n++)
            {
                var team = arena.Entries.FirstOrDefault(e => e.Name.Equals($"team_{n:D2}.viv", StringComparison.OrdinalIgnoreCase));
                if (team is null) continue;
                var teamViv = arena.Read(team);
                var logoEntry = VivArchive.Parse(teamViv).FirstOrDefault(e => e.Name.Equals($"ilogo_{n:D3}.fsh", StringComparison.OrdinalIgnoreCase));
                if (logoEntry is null) continue;
                var bank = RefPack.Unwrap(teamViv.AsSpan((int)logoEntry.Offset, (int)logoEntry.Size).ToArray());
                Bgra32 ice;
                try { ice = Ice(src, $"ICE_{n:D3}.fsh"); }
                catch (InvalidDataException) { continue; }
                File.WriteAllBytes(Path.Combine(outDir, logoEntry.Name), Fsh.Resized(bank, "L256", CentreIce(ice, layout)));
                teams++;
                // the puck: top and bottom face at twice NHL 2004's size
                var puckEntry = VivArchive.Parse(teamViv).FirstOrDefault(e => e.Name.Equals($"PUCK_{n:D3}.fsh", StringComparison.OrdinalIgnoreCase));
                if (puckEntry is null) continue;
                Bgra32 puck;
                try { puck = Ice(src, $"puck_{n:D3}.fsh"); }
                catch (InvalidDataException) { continue; }
                if (puck.Width != 128 || puck.Height != 256) continue;
                var puckBank = RefPack.Unwrap(teamViv.AsSpan((int)puckEntry.Offset, (int)puckEntry.Size).ToArray());
                puckBank = Fsh.Resized(puckBank, "PUKT", Disc(puck, PuckTop, 128));
                puckBank = Fsh.Resized(puckBank, "PUKB", Disc(puck, PuckBottom, 128));
                File.WriteAllBytes(Path.Combine(outDir, puckEntry.Name), puckBank);
            }
            log?.Report(UiText.T($"  {season}: Mittelkreise und Pucks in HD", $"  {season}: centre ice and pucks in HD"));
        }
        File.WriteAllText(Path.Combine(dir, "ice.json"), JsonSerializer.Serialize(new { Version }));
        return teams;
    }

    /// <summary>The season's HD arena.viv (built once and kept until its sources change), or nothing without an import.</summary>
    public static Install.OverlayFile? Overlay(Install.Workspace ws, string season)
    {
        var dir = Dir(ws);
        if (!File.Exists(Path.Combine(dir, "ice.json"))) return null;
        var logoArena = Path.Combine(LegacyImport.Dir(ws), "logos", season, ArenaViv);
        var source = File.Exists(logoArena) ? logoArena : Path.Combine(ws.BaseDir, ArenaViv);
        bool shield = season is LegacyImport.Rosters.Nhl06 or LegacyImport.Rosters.Nhl07;
        var commonDir = Path.Combine(dir, shield ? New[0] : Old[0]);
        var centreDir = Path.Combine(dir, season);
        var key = string.Join("|", Version, season, Stamp(source), Stamp(Path.Combine(dir, "ice.json")));
        var output = Path.Combine(dir, $"arena-{season}.viv");
        var stampFile = output + ".json";
        string? sha = null;
        if (File.Exists(output) && File.Exists(stampFile))
        {
            try
            {
                var s = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(stampFile));
                if (s is not null && s.GetValueOrDefault("key") == key) sha = s.GetValueOrDefault("sha");
            }
            catch (JsonException) { }
        }
        if (sha is null)
        {
            Build(source, commonDir, Directory.Exists(centreDir) ? centreDir : null, output);
            using (var fs = File.OpenRead(output)) sha = Convert.ToHexStringLower(SHA256.HashData(fs));
            File.WriteAllText(stampFile, JsonSerializer.Serialize(new Dictionary<string, string> { ["key"] = key, ["sha"] = sha }));
        }
        return Install.OverlayFile.FromFile(GamePath, output, sha, $"legacy:hd ice {season}");
    }

    private static string Stamp(string file)
    {
        var info = new FileInfo(file);
        return info.Exists ? $"{info.Length}:{info.LastWriteTimeUtc.Ticks}" : "-";
    }

    private static void Build(string source, string commonDir, string? centreDir, string output)
    {
        using var arena = VivArchive.Open(source);
        var items = arena.Entries.Select(e =>
        {
            var lower = e.Name.ToLowerInvariant();
            string? folder = lower == "common.viv" ? commonDir : lower.StartsWith("team_") ? centreDir : null;
            if (folder is null || !Directory.Exists(folder)) return new BigfItem(e.Name, e.Size, s => arena.CopyTo(e, s));
            var inner = arena.Read(e);
            bool changed = false;
            var list = VivArchive.Parse(inner).Select(m =>
            {
                var file = Path.Combine(folder, m.Name);
                if (!File.Exists(file)) return new BigfItem(m.Name, m.Size, s => s.Write(inner, (int)m.Offset, (int)m.Size));
                changed = true;
                return BigfItem.Of(m.Name, RefPack.Store(File.ReadAllBytes(file)));
            }).ToList();
            return changed ? BigfItem.Of(e.Name, BigfWriter.ToBytes(list)) : new BigfItem(e.Name, e.Size, s => arena.CopyTo(e, s));
        }).ToList();
        var tmp = output + ".tmp";
        using (var fs = new FileStream(tmp, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20))
            BigfWriter.Write(fs, items);
        File.Move(tmp, output, overwrite: true);
    }

    // ---- pictures -----------------------------------------------------------------------------------

    private static Bgra32 Ice(byte[] iceBig, string name)
    {
        var entry = VivArchive.Parse(iceBig).FirstOrDefault(e => e.Name.Equals(name, StringComparison.OrdinalIgnoreCase))
                    ?? throw new InvalidDataException($"{name} not in IceTxtrs.big");
        var bank = RefPack.Unwrap(iceBig.AsSpan((int)entry.Offset, (int)entry.Size).ToArray());
        return Fsh.Decode(bank, Fsh.Entries(bank)[0]);
    }

    /// <summary>NHL 06/07's pale ice art back to full colour: each pixel's distance from the ice colour scaled up.</summary>
    private static Bgra32 Unfade(Bgra32 img, double fade = Fade)
    {
        var px = (byte[])img.Pixels.Clone();
        byte[] bg = [238, 237, 238];   // B G R of their ice
        for (int i = 0; i < px.Length; i += 4)
            for (int c = 0; c < 3; c++)
                px[i + c] = (byte)Math.Clamp(Math.Round(bg[c] + (px[i + c] - bg[c]) / fade), 0, 255);
        return new Bgra32(img.Width, img.Height, px);
    }

    private static Bgra32 Cut(Bgra32 img, int x0, int y0, int x1, int y1)
    {
        // trimmed to the ink (pixels away from the ice colour) inside the window
        int ix0 = x1, iy0 = y1, ix1 = x0, iy1 = y0;
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
                if (Ink(img.Pixels, (y * img.Width + x) * 4, 45))
                {
                    ix0 = Math.Min(ix0, x); iy0 = Math.Min(iy0, y); ix1 = Math.Max(ix1, x); iy1 = Math.Max(iy1, y);
                }
        if (ix1 < ix0) (ix0, iy0, ix1, iy1) = (x0, y0, x1 - 1, y1 - 1);
        int w = ix1 - ix0 + 1, h = iy1 - iy0 + 1;
        var px = new byte[w * h * 4];
        for (int y = 0; y < h; y++)
            Array.Copy(img.Pixels, ((iy0 + y) * img.Width + ix0) * 4, px, y * w * 4, w * 4);
        return new Bgra32(w, h, px);
    }

    private static bool Ink(byte[] p, int i, int threshold) =>
        Math.Max(Math.Abs(p[i] - 238), Math.Max(Math.Abs(p[i + 1] - 237), Math.Abs(p[i + 2] - 238))) > threshold;

    /// <summary>A logo on NHL 2004's badge (EA SPORTS, NHL, NHLPA): the badge's ice colour, the logo where the old one's ink was, <paramref name="scale"/>× the size.</summary>
    private static Bgra32 OnBadge(Bgra32 old, Bgra32 logo, int scale)
    {
        int w = old.Width * scale, h = old.Height * scale;
        // the old logo's extent (pixels darker than its background by 40)
        byte bb = old.Pixels[0], bg = old.Pixels[1], br = old.Pixels[2];
        int x0 = old.Width, y0 = old.Height, x1 = -1, y1 = -1;
        for (int y = 0; y < old.Height; y++)
            for (int x = 0; x < old.Width; x++)
            {
                int i = (y * old.Width + x) * 4;
                if (Math.Abs(old.Pixels[i] - bb) + Math.Abs(old.Pixels[i + 1] - bg) + Math.Abs(old.Pixels[i + 2] - br) > 60)
                { x0 = Math.Min(x0, x); y0 = Math.Min(y0, y); x1 = Math.Max(x1, x); y1 = Math.Max(y1, y); }
            }
        if (x1 < 0) (x0, y0, x1, y1) = (0, 0, old.Width - 1, old.Height - 1);
        double bw = (x1 - x0 + 1) * scale, bh = (y1 - y0 + 1) * scale;
        double k = Math.Min(bw / logo.Width, bh / logo.Height);
        int lw = Math.Max(1, (int)Math.Round(logo.Width * k)), lh = Math.Max(1, (int)Math.Round(logo.Height * k));
        var fitted = Imaging.Picture.Resize(logo, lw, lh);
        var px = new byte[w * h * 4];
        for (int i = 0; i < px.Length; i += 4) { px[i] = bb; px[i + 1] = bg; px[i + 2] = br; px[i + 3] = 255; }
        int ox = (int)Math.Round((x0 + x1 + 1) * scale / 2.0 - lw / 2.0), oy = (int)Math.Round((y0 + y1 + 1) * scale / 2.0 - lh / 2.0);
        for (int y = 0; y < lh; y++)
            for (int x = 0; x < lw; x++)
            {
                int tx = ox + x, ty = oy + y;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
                int s = (y * lw + x) * 4, d = (ty * w + tx) * 4;
                // their ice colour becomes the badge's
                for (int c = 0; c < 3; c++)
                {
                    double ice = c == 0 ? 238 : c == 1 ? 237 : 238, own = c == 0 ? bb : c == 1 ? bg : br;
                    px[d + c] = (byte)Math.Clamp(Math.Round(fitted.Pixels[s + c] - ice + own), 0, 255);
                }
            }
        return new Bgra32(w, h, px);
    }

    /// <summary>The disc <paramref name="c"/> of <paramref name="img"/> filling a <paramref name="size"/>² picture (bilinear).</summary>
    private static Bgra32 Disc(Bgra32 img, (double X, double Y, double R) c, int size)
    {
        var px = new byte[size * size * 4];
        double step = 2 * c.R / size;
        for (int oy = 0; oy < size; oy++)
            for (int ox = 0; ox < size; ox++)
            {
                double sx = Math.Clamp(c.X - c.R + (ox + 0.5) * step, 0, img.Width - 1), sy = Math.Clamp(c.Y - c.R + (oy + 0.5) * step, 0, img.Height - 1);
                int x0 = (int)sx, y0 = (int)sy, x1 = Math.Min(x0 + 1, img.Width - 1), y1 = Math.Min(y0 + 1, img.Height - 1);
                double fx = sx - x0, fy = sy - y0;
                int d = (oy * size + ox) * 4;
                for (int k = 0; k < 4; k++)
                {
                    double v = (img.Pixels[(y0 * img.Width + x0) * 4 + k] * (1 - fx) + img.Pixels[(y0 * img.Width + x1) * 4 + k] * fx) * (1 - fy)
                             + (img.Pixels[(y1 * img.Width + x0) * 4 + k] * (1 - fx) + img.Pixels[(y1 * img.Width + x1) * 4 + k] * fx) * fy;
                    px[d + k] = (byte)Math.Round(v);
                }
                px[d + 3] = 255;
            }
        return new Bgra32(size, size, px);
    }

    /// <summary>
    /// A team's centre ice from NHL 06/07's ice (1024×1024) in NHL 2004's layout: the red line taken out
    /// (NHL 2004 draws its own), at the rink's scale, the ice around the art plain, colours back to full strength.
    /// </summary>
    private static Bgra32 CentreIce(Bgra32 ice, Layout at)
    {
        double CentreX = at.X, CentreY = at.Y, Fade = at.Fade;
        int w = ice.Width, h = ice.Height;
        if (w != 1024 || h != 1024) ice = Imaging.Picture.Resize(ice, w = 1024, h = 1024);
        var src = new double[w * h * 3];
        for (int i = 0, j = 0; i < src.Length; i += 3, j += 4)
        {
            src[i] = ice.Pixels[j]; src[i + 1] = ice.Pixels[j + 1]; src[i + 2] = ice.Pixels[j + 2];
        }
        // red line out: each row from the ice left of it to the ice right of it
        int left = LineX0 - LineGap, right = LineX1 + LineGap;
        for (int y = 0; at.RedLine && y < h; y++)
            for (int x = left + 1; x < right; x++)
            {
                double t = (x - left) / (double)(right - left);
                for (int c = 0; c < 3; c++)
                    src[(y * w + x) * 3 + c] = src[(y * w + left) * 3 + c] * (1 - t) + src[(y * w + right) * 3 + c] * t;
            }
        double[] bg = [238, 237, 238];
        bool InkAt(int x, int y)
        {
            int i = (y * w + x) * 3;
            return Math.Max(Math.Abs(src[i] - bg[0]), Math.Max(Math.Abs(src[i + 1] - bg[1]), Math.Abs(src[i + 2] - bg[2]))) > 28;
        }
        // the art's outer radius: the largest ring with ink on more than 2 % of it
        double radius = 300;
        for (int r = 405; r > 150; r -= 2)
        {
            int n = 0, hit = 0;
            for (int k = 0; k < 720; k++)
            {
                double a = k * Math.PI / 360;
                int x = (int)Math.Round(CentreX + r * Math.Cos(a)), y = (int)Math.Round(CentreY + r * Math.Sin(a));
                if (x < 0 || y < 0 || x >= w || y >= h || (at.RedLine && x >= LineX0 && x <= LineX1)) continue;
                n++;
                if (InkAt(x, y)) hit++;
            }
            if (n > 0 && hit > 0.02 * n) { radius = r; break; }
        }
        // one scale for every team, the rink's: the 15-foot circle is r 85.7 of 256 in NHL 2004's and r 308.3 in
        // NHL 06/07's (Pittsburgh, the same art in both); each art kept whole (its ring at most 124 of 128).
        const int Size = 1024;
        double half = Math.Max(128 * at.Ring15 / 85.7, radius * 128 / 124), step = 2 * half / Size;
        var px = new byte[Size * Size * 4];
        for (int oy = 0; oy < Size; oy++)
            for (int ox = 0; ox < Size; ox++)
            {
                double sx = CentreX - half + (ox + 0.5) * step - 0.5, sy = CentreY - half + (oy + 0.5) * step - 0.5;
                double dist = Math.Sqrt((sx - CentreX) * (sx - CentreX) + (sy - CentreY) * (sy - CentreY));
                double keep = Math.Clamp((radius * 1.04 - dist) / (radius * 0.03), 0, 1);
                int d = (oy * Size + ox) * 4;
                for (int c = 0; c < 3; c++)
                {
                    double v = bg[c];
                    if (keep > 0 && sx >= 0 && sy >= 0 && sx <= w - 1 && sy <= h - 1)
                    {
                        int x0 = (int)sx, y0 = (int)sy, x1 = Math.Min(x0 + 1, w - 1), y1 = Math.Min(y0 + 1, h - 1);
                        double fx = sx - x0, fy = sy - y0;
                        double s = (src[(y0 * w + x0) * 3 + c] * (1 - fx) + src[(y0 * w + x1) * 3 + c] * fx) * (1 - fy)
                                 + (src[(y1 * w + x0) * 3 + c] * (1 - fx) + src[(y1 * w + x1) * 3 + c] * fx) * fy;
                        v = bg[c] + (s - bg[c]) / Fade;
                        v = v * keep + bg[c] * (1 - keep);
                    }
                    px[d + c] = (byte)Math.Clamp(Math.Round(v), 0, 255);
                }
                px[d + 3] = 255;
            }
        return new Bgra32(Size, Size, px);
    }
}
