using SteelBlades.Core.Archives;

namespace SteelBlades.Core.Imaging;

/// <summary>
/// GIF89a writer for the front end's small team logos (a few thousand pixels): palette by median cut
/// (up to 255 colours), pixels with alpha below 128 become a transparent index, LZW as the format wants.
/// </summary>
public static class Gif
{
    public static byte[] Encode(Bgra32 img)
    {
        int n = img.Width * img.Height;
        var px = img.Pixels;
        bool transparent = false;
        var colours = new List<int>(n);
        for (int i = 0; i < n; i++)
            if (px[i * 4 + 3] < 128) transparent = true;
            else colours.Add(px[i * 4 + 2] << 16 | px[i * 4 + 1] << 8 | px[i * 4]);
        var palette = MedianCut(colours, transparent ? 255 : 256);
        int transIndex = transparent ? palette.Count : -1;
        var cache = new Dictionary<int, byte>();
        var indices = new byte[n];
        for (int i = 0; i < n; i++)
        {
            if (px[i * 4 + 3] < 128) { indices[i] = (byte)transIndex; continue; }
            int c = px[i * 4 + 2] << 16 | px[i * 4 + 1] << 8 | px[i * 4];
            if (!cache.TryGetValue(c, out var idx)) cache[c] = idx = Nearest(palette, c);
            indices[i] = idx;
        }

        using var ms = new MemoryStream();
        void U16(int v) { ms.WriteByte((byte)v); ms.WriteByte((byte)(v >> 8)); }
        ms.Write("GIF89a"u8);
        U16(img.Width); U16(img.Height);
        ms.WriteByte(0xF7);            // global colour table, 8 bits, 256 entries
        ms.WriteByte(0); ms.WriteByte(0);
        for (int i = 0; i < 256; i++)
        {
            int c = i < palette.Count ? palette[i] : 0;
            ms.WriteByte((byte)(c >> 16)); ms.WriteByte((byte)(c >> 8)); ms.WriteByte((byte)c);
        }
        if (transparent)
        {
            ms.Write([0x21, 0xF9, 4, 0x01, 0, 0, (byte)transIndex, 0]);
        }
        ms.WriteByte(0x2C); U16(0); U16(0); U16(img.Width); U16(img.Height); ms.WriteByte(0);
        ms.WriteByte(8);
        var data = Lzw(indices, 8);
        for (int p = 0; p < data.Length; p += 255)
        {
            int len = Math.Min(255, data.Length - p);
            ms.WriteByte((byte)len);
            ms.Write(data, p, len);
        }
        ms.WriteByte(0);
        ms.WriteByte(0x3B);
        return ms.ToArray();
    }

    private static byte Nearest(List<int> palette, int c)
    {
        int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255, best = 0, bestD = int.MaxValue;
        for (int i = 0; i < palette.Count; i++)
        {
            int p = palette[i], dr = (p >> 16 & 255) - r, dg = (p >> 8 & 255) - g, db = (p & 255) - b;
            int d = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
            if (d < bestD) { bestD = d; best = i; }
        }
        return (byte)best;
    }

    private static List<int> MedianCut(List<int> colours, int max)
    {
        var distinct = colours.Distinct().ToList();
        if (distinct.Count <= max) return distinct.Count > 0 ? distinct : [0];
        var boxes = new List<List<int>> { colours };
        while (boxes.Count < max)
        {
            // Split the box with the widest channel range (weighted by its pixel count).
            int bi = -1, ch = 0; long bestScore = 0;
            for (int i = 0; i < boxes.Count; i++)
            {
                if (boxes[i].Count < 2) continue;
                for (int c = 0; c < 3; c++)
                {
                    int sh = 16 - 8 * c, lo = 255, hi = 0;
                    foreach (var v in boxes[i]) { int x = v >> sh & 255; lo = Math.Min(lo, x); hi = Math.Max(hi, x); }
                    long score = (long)(hi - lo) * boxes[i].Count;
                    if (hi > lo && score > bestScore) { bestScore = score; bi = i; ch = c; }
                }
            }
            if (bi < 0) break;
            int shift = 16 - 8 * ch;
            var sorted = boxes[bi].OrderBy(v => v >> shift & 255).ToList();
            int mid = sorted.Count / 2;
            boxes[bi] = sorted.GetRange(0, mid);
            boxes.Add(sorted.GetRange(mid, sorted.Count - mid));
        }
        return [.. boxes.Where(b => b.Count > 0).Select(b =>
        {
            long r = 0, g = 0, bl = 0;
            foreach (var v in b) { r += v >> 16 & 255; g += v >> 8 & 255; bl += v & 255; }
            return (int)(r / b.Count) << 16 | (int)(g / b.Count) << 8 | (int)(bl / b.Count);
        })];
    }

    private static byte[] Lzw(byte[] indices, int minCode)
    {
        int clear = 1 << minCode, end = clear + 1;
        var output = new List<byte>();
        int bitBuf = 0, bitCount = 0, codeSize = minCode + 1, next = end + 1;
        void Emit(int code)
        {
            bitBuf |= code << bitCount; bitCount += codeSize;
            while (bitCount >= 8) { output.Add((byte)bitBuf); bitBuf >>= 8; bitCount -= 8; }
        }
        var table = new Dictionary<int, int>();
        Emit(clear);
        int prefix = indices.Length > 0 ? indices[0] : 0;
        for (int i = 1; i < indices.Length; i++)
        {
            int k = indices[i], key = prefix << 8 | k;
            if (table.TryGetValue(key, out var code)) { prefix = code; continue; }
            Emit(prefix);
            if (next < 4096)
            {
                table[key] = next++;
                if (next > 1 << codeSize && codeSize < 12) codeSize++;
            }
            else
            {
                Emit(clear);
                table.Clear(); next = end + 1; codeSize = minCode + 1;
            }
            prefix = k;
        }
        Emit(prefix);
        Emit(end);
        if (bitCount > 0) output.Add((byte)bitBuf);
        return [.. output];
    }
}
