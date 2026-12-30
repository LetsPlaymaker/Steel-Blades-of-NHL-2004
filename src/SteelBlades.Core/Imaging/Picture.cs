using System.Windows.Media;
using System.Windows.Media.Imaging;
using SteelBlades.Core.Archives;

namespace SteelBlades.Core.Imaging;

/// <summary>Loading, scaling and saving of the small pictures the NHL 05/06 import writes.</summary>
public static class Picture
{
    public static Bgra32 Load(byte[] file)
    {
        using var ms = new MemoryStream(file);
        var frame = BitmapDecoder.Create(ms, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad).Frames[0];
        var bgra = new FormatConvertedBitmap(frame, PixelFormats.Bgra32, null, 0);
        var px = new byte[bgra.PixelWidth * bgra.PixelHeight * 4];
        bgra.CopyPixels(px, bgra.PixelWidth * 4, 0);
        return new Bgra32(bgra.PixelWidth, bgra.PixelHeight, px);
    }

    /// <summary>PNG of the picture, with its alpha.</summary>
    public static byte[] SavePng(Bgra32 img)
    {
        var src = BitmapSource.Create(img.Width, img.Height, 96, 96, PixelFormats.Bgra32, null, img.Pixels, img.Width * 4);
        var enc = new PngBitmapEncoder();
        enc.Frames.Add(BitmapFrame.Create(src));
        using var ms = new MemoryStream();
        enc.Save(ms);
        return ms.ToArray();
    }

    /// <summary>Baseline JPEG of the picture (alpha ignored).</summary>
    public static byte[] SaveJpeg(Bgra32 img, int quality = 92)
    {
        var src = BitmapSource.Create(img.Width, img.Height, 96, 96, PixelFormats.Bgra32, null, img.Pixels, img.Width * 4);
        var rgb = new FormatConvertedBitmap(src, PixelFormats.Bgr24, null, 0);
        var enc = new JpegBitmapEncoder { QualityLevel = quality };
        enc.Frames.Add(BitmapFrame.Create(rgb));
        using var ms = new MemoryStream();
        enc.Save(ms);
        return ms.ToArray();
    }

    /// <summary>Lanczos-3 resampling (separable), premultiplied alpha.</summary>
    public static Bgra32 Resize(Bgra32 img, int width, int height)
    {
        var tmp = Pass(Premultiply(img.Pixels), img.Width, img.Height, width, horizontal: true);
        var res = Pass(tmp, width, img.Height, height, horizontal: false);
        var px = new byte[width * height * 4];
        for (int i = 0; i < width * height; i++)
        {
            float a = Math.Clamp(res[i * 4 + 3], 0f, 255f);
            for (int c = 0; c < 3; c++)
                px[i * 4 + c] = (byte)Math.Clamp(a > 0.5f ? res[i * 4 + c] * 255f / a + 0.5f : 0f, 0f, 255f);
            px[i * 4 + 3] = (byte)(a + 0.5f);
        }
        return new Bgra32(width, height, px);
    }

    private static float[] Premultiply(byte[] px)
    {
        var f = new float[px.Length];
        for (int i = 0; i < px.Length; i += 4)
        {
            float a = px[i + 3];
            f[i] = px[i] * a / 255f;
            f[i + 1] = px[i + 1] * a / 255f;
            f[i + 2] = px[i + 2] * a / 255f;
            f[i + 3] = a;
        }
        return f;
    }

    private static float[] Pass(float[] src, int w, int h, int newSize, bool horizontal)
    {
        int oldSize = horizontal ? w : h;
        int outW = horizontal ? newSize : w, outH = horizontal ? h : newSize;
        var dst = new float[outW * outH * 4];
        double scale = (double)newSize / oldSize;
        double support = 3 * Math.Max(1, 1 / scale);
        for (int o = 0; o < newSize; o++)
        {
            double center = (o + 0.5) / scale - 0.5;
            int lo = (int)Math.Floor(center - support), hi = (int)Math.Ceiling(center + support);
            var weights = new List<(int Index, float W)>();
            double sum = 0;
            for (int s = lo; s <= hi; s++)
            {
                double x = (s - center) * Math.Min(1, scale);
                double wgt = Lanczos(x);
                if (wgt == 0) continue;
                weights.Add((Math.Clamp(s, 0, oldSize - 1), (float)wgt));
                sum += wgt;
            }
            int lines = horizontal ? h : w;
            for (int line = 0; line < lines; line++)
            {
                int d = (horizontal ? line * outW + o : o * outW + line) * 4;
                foreach (var (index, wgt) in weights)
                {
                    int s = (horizontal ? line * w + index : index * w + line) * 4;
                    float k = (float)(wgt / sum);
                    dst[d] += src[s] * k;
                    dst[d + 1] += src[s + 1] * k;
                    dst[d + 2] += src[s + 2] * k;
                    dst[d + 3] += src[s + 3] * k;
                }
            }
        }
        return dst;
    }

    private static double Lanczos(double x)
    {
        x = Math.Abs(x);
        if (x < 1e-9) return 1;
        if (x >= 3) return 0;
        double px = Math.PI * x;
        return 3 * Math.Sin(px) * Math.Sin(px / 3) / (px * px);
    }
}
