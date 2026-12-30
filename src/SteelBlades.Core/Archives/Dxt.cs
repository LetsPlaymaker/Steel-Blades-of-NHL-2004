using System.Buffers.Binary;

namespace SteelBlades.Core.Archives;

/// <summary>
/// DXT1 (FSH 0x60) and DXT3 (0x61) encoder for pictures written into NHL 2004's texture banks.
/// Per block: end points on the main colour axis (power iteration), each pixel to the nearest of
/// the four colours. DXT1 blocks with transparent pixels use the three-colour mode.
/// </summary>
public static class Dxt
{
    public static int BlockBytes(int code) => code == 0x60 ? 8 : 16;

    public static int Size(int code, int w, int h) => Math.Max(1, (w + 3) / 4) * Math.Max(1, (h + 3) / 4) * BlockBytes(code);

    /// <summary>The picture and <paramref name="mips"/> halved copies, encoded one after another.</summary>
    public static byte[] EncodeWithMips(Bgra32 img, int code, int mips)
    {
        using var ms = new MemoryStream();
        for (int level = 0; level <= mips; level++)
        {
            ms.Write(Encode(img, code));
            if (level < mips) img = Imaging.Picture.Resize(img, Math.Max(1, img.Width / 2), Math.Max(1, img.Height / 2));
        }
        return ms.ToArray();
    }

    public static byte[] Encode(Bgra32 img, int code)
    {
        if (code is not (0x60 or 0x61)) throw new NotSupportedException($"DXT encoder: format 0x{code:X2}.");
        int bw = Math.Max(1, (img.Width + 3) / 4), bh = Math.Max(1, (img.Height + 3) / 4);
        var output = new byte[bw * bh * BlockBytes(code)];
        Span<int> px = stackalloc int[64];
        int p = 0;
        for (int by = 0; by < bh; by++)
            for (int bx = 0; bx < bw; bx++, p += BlockBytes(code))
            {
                for (int i = 0; i < 16; i++)
                {
                    int x = Math.Min(bx * 4 + (i & 3), img.Width - 1), y = Math.Min(by * 4 + (i >> 2), img.Height - 1);
                    int q = (y * img.Width + x) * 4;
                    px[i * 4] = img.Pixels[q + 2];
                    px[i * 4 + 1] = img.Pixels[q + 1];
                    px[i * 4 + 2] = img.Pixels[q];
                    px[i * 4 + 3] = img.Pixels[q + 3];
                }
                var block = output.AsSpan(p, BlockBytes(code));
                if (code == 0x61)
                {
                    ulong alpha = 0;
                    for (int i = 0; i < 16; i++) alpha |= (ulong)((px[i * 4 + 3] * 15 + 127) / 255) << (4 * i);
                    BinaryPrimitives.WriteUInt64LittleEndian(block, alpha);
                    ColourBlock(px, block[8..], transparentAllowed: false);
                }
                else ColourBlock(px, block, transparentAllowed: true);
            }
        return output;
    }

    private static void ColourBlock(Span<int> px, Span<byte> dst, bool transparentAllowed)
    {
        Span<bool> opaque = stackalloc bool[16];
        int nOpaque = 0;
        for (int i = 0; i < 16; i++) if (opaque[i] = !transparentAllowed || px[i * 4 + 3] > 127) nOpaque++;
        bool transparent = transparentAllowed && nOpaque < 16;
        if (nOpaque == 0)
        {
            BinaryPrimitives.WriteUInt16LittleEndian(dst, 0);
            BinaryPrimitives.WriteUInt16LittleEndian(dst[2..], 0);
            BinaryPrimitives.WriteUInt32LittleEndian(dst[4..], 0xFFFFFFFF);
            return;
        }
        // Mean and main axis of the opaque pixels.
        double mr = 0, mg = 0, mb = 0;
        for (int i = 0; i < 16; i++) if (opaque[i]) { mr += px[i * 4]; mg += px[i * 4 + 1]; mb += px[i * 4 + 2]; }
        mr /= nOpaque; mg /= nOpaque; mb /= nOpaque;
        double crr = 0, crg = 0, crb = 0, cgg = 0, cgb = 0, cbb = 0;
        for (int i = 0; i < 16; i++)
        {
            if (!opaque[i]) continue;
            double r = px[i * 4] - mr, g = px[i * 4 + 1] - mg, b = px[i * 4 + 2] - mb;
            crr += r * r; crg += r * g; crb += r * b; cgg += g * g; cgb += g * b; cbb += b * b;
        }
        double ar = 0.577, ag = 0.577, ab = 0.577;
        for (int k = 0; k < 6; k++)
        {
            double nr = crr * ar + crg * ag + crb * ab, ng = crg * ar + cgg * ag + cgb * ab, nb = crb * ar + cgb * ag + cbb * ab;
            double len = Math.Sqrt(nr * nr + ng * ng + nb * nb);
            if (len < 1e-9) break;
            ar = nr / len; ag = ng / len; ab = nb / len;
        }
        double lo = double.MaxValue, hi = double.MinValue;
        for (int i = 0; i < 16; i++)
        {
            if (!opaque[i]) continue;
            double t = (px[i * 4] - mr) * ar + (px[i * 4 + 1] - mg) * ag + (px[i * 4 + 2] - mb) * ab;
            lo = Math.Min(lo, t); hi = Math.Max(hi, t);
        }
        int q0 = Pack(mr + ar * hi, mg + ag * hi, mb + ab * hi), q1 = Pack(mr + ar * lo, mg + ag * lo, mb + ab * lo);
        Span<int> pal = stackalloc int[12];
        if (transparent)
        {
            if (q0 > q1) (q0, q1) = (q1, q0);
            Unpack(q0, pal, 0); Unpack(q1, pal, 3);
            for (int c = 0; c < 3; c++) pal[6 + c] = (pal[c] + pal[3 + c]) / 2;
        }
        else
        {
            if (q0 < q1) (q0, q1) = (q1, q0);
            if (q0 == q1)
            {
                if (q0 > 0) q1 = q0 - 1; else q0 = 1;
            }
            Unpack(q0, pal, 0); Unpack(q1, pal, 3);
            for (int c = 0; c < 3; c++)
            {
                pal[6 + c] = (2 * pal[c] + pal[3 + c]) / 3;
                pal[9 + c] = (pal[c] + 2 * pal[3 + c]) / 3;
            }
        }
        int colours = transparent ? 3 : 4;
        uint idx = 0;
        for (int i = 0; i < 16; i++)
        {
            int best = 3;
            if (opaque[i])
            {
                int bestD = int.MaxValue;
                for (int k = 0; k < colours; k++)
                {
                    int dr = px[i * 4] - pal[k * 3], dg = px[i * 4 + 1] - pal[k * 3 + 1], db = px[i * 4 + 2] - pal[k * 3 + 2];
                    int d = dr * dr + dg * dg + db * db;
                    if (d < bestD) { bestD = d; best = k; }
                }
            }
            idx |= (uint)best << (2 * i);
        }
        BinaryPrimitives.WriteUInt16LittleEndian(dst, (ushort)q0);
        BinaryPrimitives.WriteUInt16LittleEndian(dst[2..], (ushort)q1);
        BinaryPrimitives.WriteUInt32LittleEndian(dst[4..], idx);
    }

    private static int Pack(double r, double g, double b)
    {
        int R = (int)Math.Round(Math.Clamp(r, 0, 255) * 31 / 255), G = (int)Math.Round(Math.Clamp(g, 0, 255) * 63 / 255),
            B = (int)Math.Round(Math.Clamp(b, 0, 255) * 31 / 255);
        return R << 11 | G << 5 | B;
    }

    private static void Unpack(int v, Span<int> pal, int at)
    {
        pal[at] = ((v >> 11) & 31) * 255 / 31;
        pal[at + 1] = ((v >> 5) & 63) * 255 / 63;
        pal[at + 2] = (v & 31) * 255 / 31;
    }
}
