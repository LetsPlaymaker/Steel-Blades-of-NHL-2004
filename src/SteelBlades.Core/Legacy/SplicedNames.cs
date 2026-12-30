namespace SteelBlades.Core.Legacy;

/// <summary>
/// Commentary names Jim Hughson never recorded, built from pieces of his recordings of other names (decided by
/// the player 28.12.2026 after listening: one variant per name). NHL 06 (the last game with his voice) lacks the
/// rookies of 2005-06: Crosby, Ovechkin, Phaneuf, Vanek, Prucha; and of 2006-07: Bourque, Coburn, Getzlaf,
/// Giordano, Parise, Penner, Suter, Weber, Wideman (second round, the player's picks of work\scratch\names\hoeren2)
/// and 43 more (rounds 3 and 4, hoeren3 / hoeren4). A piece with EndMs -1 runs to the end of the take.
///
/// Each piece: a take of a name in the bank (NHL 2004's, or an NHL 06 name <see cref="CommentaryImport"/> added),
/// cut in milliseconds. As tools\scripts\splice.py build: decoded, resampled to the first piece's rate,
/// level-matched to the first piece (RMS of the voiced part), joined with a 12 ms equal-power crossfade, 5 ms
/// fades at both ends, then encoded as MicroTalk (<see cref="MicroTalk.Encode"/>). Nothing of it is shipped:
/// the import builds it from the player's discs.
/// </summary>
public static class SplicedNames
{
    /// <summary>A piece: <paramref name="Take"/> is the take's place among the name's category-0 takes in the bank.</summary>
    public sealed record Piece(int Number, int Take, int StartMs, int EndMs = -1);

    public sealed record Recipe(int Number, string Name, Piece[] Pieces);

    public static readonly Recipe[] Recipes =
    [
        new(6328, "Crosby", [new(160, 1, 40, 470), new(516, 1, 355)]),                      // Cross + "-by" (Maltby)
        new(6378, "Ovechkin", [new(2292, 0, 0, 105), new(2208, 0, 370, 620), new(1181, 0, 355)]),  // O (Okunev) + vich (Malevich) + kin (Saskin)
        new(6384, "Phaneuf", [new(1305, 0, 0, 200), new(8415, 0, 0)]),                      // Fa (Fast) + Neff
        new(6386, "Prucha", [new(580, 0, 0, 180), new(809, 0, 295)]),                       // Pru (Prusek) + ka (Straka)
        new(6411, "Vanek", [new(872, 0, 0, 205), new(5944, 0, 440)]),                       // Va (Van Allen) + nek (Stepanek)
        // 2006-07 rookies (second round, picked by the player 28.12.2026)
        new(6316, "Bourque", [new(101, 0, 0)]),                                             // Burke, said the same
        new(6324, "Coburn", [new(3631, 0, 0, 280), new(5712, 0, 300)]),                     // Co (Cole) + burn (Blackburn)
        new(6338, "Getzlaf", [new(306, 0, 0, 120), new(736, 0, 300, 390), new(2098, 0, 0, 320)]),  // Ge (Guerin) + ts (Betts) + Laff (Laffi)
        new(9709, "Giordano", [new(5967, 0, 0, 205), new(566, 0, 160)]),                    // Jor (Jorgenson) + dano (Modano)
        new(6380, "Parise", [new(641, 0, 0, 150), new(3200, 1, 0, 335)]),                   // Pa (Patrick) + Rees (Reasoner)
        new(9692, "Penner", [new(8431, 0, 0, 150), new(7928, 0, 265)]),                     // Pen (Pentikainen) + ner (Klenner)
        new(6402, "Suter", [new(3058, 1, 0, 320), new(763, 0, 355)]),                       // Sou (Souray) + ter (Foster)
        new(9739, "Weber", [new(955, 0, 0, 330), new(506, 0, 270)]),                        // Webb + ber (Gerber)
        new(6414, "Wideman", [new(854, 0, 0, 295), new(5820, 0, 245)]),                     // Wi (Wiseman) + dman (Rodman)
        // 2006-07, rounds 3 and 4 (28.12.2026): same-sounding recordings (Dallman = Dahlman, Perrault = Perreault,
        // Regier = Regehr, Janssen = Jansson) and pieces cut by work\scratch\names\autosplice.py; the player kept these.
        new(9767, "Bernier", [new(7956, 0, 0, 220), new(87, 0, 340)]),  // bernier-b
        new(6313, "Bieksa", [new(3106, 0, 0, 320), new(5933, 0, 170)]),  // bieksa-a
        new(6320, "Campoli", [new(1285, 0, 0, 220), new(3753, 0, 0)]),  // campoli-b
        new(6326, "Craig", [new(8440, 0, 0, 210), new(5273, 0, 470)]),  // craig-c
        new(6329, "Dallman", [new(70, 0, 0)]),  // dallman-a
        new(6333, "Endicott", [new(8346, 0, 0, 390), new(7575, 0, 180, 270), new(277, 0, 370)]),  // endicott-b
        new(9733, "Ferland", [new(5839, 0, 0, 240), new(976, 0, 290)]),  // ferland-b
        new(6334, "Fleischmann", [new(5579, 0, 0, 340), new(3860, 0, 340)]),  // fleischmann-a
        new(6341, "Gorges", [new(5748, 0, 0, 320), new(5755, 0, 490)]),  // gorges-a
        new(9698, "Guite", [new(7612, 0, 0, 320), new(7973, 0, 340)]),  // guite-b
        new(6343, "Hauser", [new(7141, 0, 0, 310), new(7636, 0, 390)]),  // hauser-c
        new(6302, "Heward", [new(214, 0, 0, 330), new(892, 0, 0)]),  // heward-a
        new(6345, "Hoggan", [new(8384, 0, 0, 220), new(1227, 0, 340)]),  // hoggan-c
        new(6347, "Holt", [new(2145, 0, 0, 220), new(8423, 0, 510)]),  // holt-a
        new(6348, "Howard", [new(7932, 0, 0, 310), new(892, 0, 0)]),  // howard-c
        new(6350, "Janssen", [new(6080, 0, 0)]),  // janssen-a
        new(9740, "Klein", [new(3672, 0, 0, 150), new(622, 0, 280)]),  // klein-c
        new(6356, "Klepis", [new(414, 0, 0, 430), new(5919, 0, 180, 330), new(3738, 0, 440)]),  // klepis-b
        new(6358, "Konopka", [new(424, 0, 0, 250), new(652, 0, 410)]),  // konopka-a
        new(9719, "Kopecky", [new(3720, 0, 0), new(8491, 0, 230)]),  // kopecky-b
        new(6359, "Kostitsyn", [new(7511, 0, 0, 450), new(2281, 0, 380)]),  // kostitsyn-a
        new(6361, "Ladd", [new(459, 0, 0, 300), new(407, 0, 290)]),  // ladd-b
        new(9732, "Lapierre", [new(5917, 0, 0, 200), new(3231, 0, 360)]),  // lapierre-c
        new(9697, "Leach", [new(7741, 0, 0, 360), new(7589, 0, 330)]),  // leach-c
        new(6363, "Lebda", [new(9179, 0, 0, 160), new(5573, 0, 380)]),  // lebda-c
        new(6367, "McGrattan", [new(541, 0, 0, 200), new(294, 0, 20, 240), new(2145, 0, 220)]),  // mcgrattan-c
        new(9707, "Nystrom", [new(8228, 0, 0, 330), new(6153, 0, 180)]),  // nystrom-a
        new(9760, "Perrault", [new(654, 1, 0)]),  // perrault-b
        new(6385, "Platt", [new(5527, 0, 0, 280), new(413, 0, 300)]),  // platt-a
        new(9758, "Ready", [new(3200, 0, 0, 280), new(1203, 0, 510)]),  // ready-c
        new(9741, "Regier", [new(3470, 0, 0)]),  // regier-a
        new(9731, "Reitz", [new(823, 0, 0, 490), new(7946, 0, 420)]),  // reitz-b
        new(6391, "Richmond", [new(713, 0, 0, 280), new(533, 0, 370)]),  // richmond-b
        new(9757, "Ruzicka", [new(3539, 0, 0, 240), new(3070, 0, 330, 360), new(7735, 0, 210)]),  // ruzicka-c
        new(9737, "Ryznar", [new(8416, 0, 0, 290), new(49, 0, 370)]),  // ryznar-a
        new(6394, "Schubert", [new(7700, 0, 0, 290), new(5700, 0, 330)]),  // schubert-b
        new(6397, "Slater", [new(783, 0, 0, 420), new(5575, 0, 280)]),  // slater-b
        new(9779, "Tarnasky", [new(5655, 0, 0, 410), new(496, 0, 180, 360), new(722, 0, 460)]),  // tarnasky-c
        new(9764, "Taticek", [new(8434, 0, 0, 280), new(3790, 0, 460, 480), new(2302, 0, 100)]),  // taticek-b
        new(6410, "Umberger", [new(8029, 0, 0, 190), new(97, 0, 290)]),  // umberger-c
        new(9766, "Welch", [new(1370, 0, 0, 260), new(5805, 0, 240)]),  // welch-b
        new(9715, "Wisniewski", [new(854, 0, 0, 380), new(7254, 0, 480, 720), new(2176, 0, 420)]),  // wisniewski-b
        new(6416, "Wolski", [new(722, 0, 0, 150), new(7720, 0, 260)]),  // wolski-c
    ];

    private const int FadeMs = 12, EdgeMs = 5, FrameMs = 10;

    /// <summary>
    /// The name as a stream for NHL 2004's bank, or null if a piece is missing. <paramref name="take"/> gives a
    /// take's stream (version 1) by number and place.
    /// </summary>
    public static byte[]? Build(Recipe recipe, Func<int, int, byte[]?> take)
    {
        var pieces = new List<(int Rate, double[] Samples)>();
        foreach (var p in recipe.Pieces)
        {
            if (take(p.Number, p.Take) is not { } stream || MicroTalk.Decode(stream) is not { } decoded) return null;
            var (samples, rate) = decoded;
            int start = (int)((long)p.StartMs * rate / 1000);
            int end = p.EndMs < 0 ? samples.Length : (int)Math.Min(samples.Length, (long)p.EndMs * rate / 1000);
            if (start >= end) return null;
            pieces.Add((rate, samples[start..end].Select(v => (double)v).ToArray()));
        }
        int outRate = pieces[0].Rate;
        double reference = VoicedRms(outRate, pieces[0].Samples);
        int fade = outRate * FadeMs / 1000;
        var result = new List<double>();
        foreach (var (rate, piece) in pieces)
        {
            var seg = rate != outRate ? Resample(piece, (double)rate / outRate) : piece;
            if (result.Count == 0)
            {
                result.AddRange(seg);
                continue;
            }
            double k = reference / VoicedRms(outRate, seg);
            for (int j = 0; j < seg.Length; j++) seg[j] *= k;
            int n = Math.Min(fade, Math.Min(result.Count, seg.Length));
            for (int j = 0; j < n; j++)
            {
                double t = (j + 0.5) / n;
                int at = result.Count - n + j;
                result[at] = result[at] * Math.Cos(t * Math.PI / 2) + seg[j] * Math.Sin(t * Math.PI / 2);
            }
            result.AddRange(seg.Skip(n));
        }
        int edge = outRate * EdgeMs / 1000;
        for (int j = 0; j < Math.Min(edge, result.Count); j++)
        {
            result[j] *= (double)j / edge;
            result[result.Count - 1 - j] *= (double)j / edge;
        }
        var pcm = result.Select(v => (short)Math.Clamp(Math.Round(v, MidpointRounding.ToEven), -32768, 32767)).ToArray();
        return MicroTalk.Encode(pcm, outRate);
    }

    /// <summary>Linear interpolation; <paramref name="factor"/> &gt; 1 = shorter.</summary>
    private static double[] Resample(double[] x, double factor)
    {
        var output = new double[(int)(x.Length / factor)];
        for (int i = 0; i < output.Length; i++)
        {
            double p = i * factor;
            int j = (int)p;
            double f = p - j;
            output[i] = x[j] * (1 - f) + (j + 1 < x.Length ? x[j + 1] : 0) * f;
        }
        return output;
    }

    /// <summary>RMS of the 10 ms frames within 15 dB of the loudest.</summary>
    private static double VoicedRms(int rate, double[] x)
    {
        int step = rate * FrameMs / 1000;
        var energies = new List<double>();
        for (int i = 0; i + step <= x.Length; i += step)
        {
            double e = 0;
            for (int j = 0; j < step; j++) e += x[i + j] * x[i + j];
            energies.Add(10 * Math.Log10(e / step + 1));
        }
        if (energies.Count == 0) return 1;
        double peak = energies.Max();
        double sum = 0;
        long count = 0;
        for (int f = 0; f < energies.Count; f++)
            if (energies[f] > peak - 15)
                for (int j = 0; j < step; j++)
                {
                    sum += x[f * step + j] * x[f * step + j];
                    count++;
                }
        double rms = Math.Sqrt(sum / Math.Max(1, count));
        return rms > 0 ? rms : 1;
    }
}
