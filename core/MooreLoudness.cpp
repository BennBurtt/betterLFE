#include "MooreLoudness.h"

#include <algorithm>
#include <cmath>

namespace subguard
{

namespace
{
    // Outer and middle ear (tvl2018 transfer_functions ff_32000 / df_32000): the gain of the
    // 4097-tap filters at each frequency, 1/24 octave from 10 Hz to 1.6 kHz: { Hz, free field, diffuse field }
    struct TransferPoint { double hz, ff, df; };
    const TransferPoint transferTable[] = {
        { 10.0000, -44.1701, -44.1695 },
        { 10.2930, -43.8842, -43.8837 },
        { 10.5946, -43.5895, -43.5891 },
        { 10.9051, -43.2855, -43.2852 },
        { 11.2246, -42.9716, -42.9714 },
        { 11.5535, -42.6472, -42.6472 },
        { 11.8921, -42.3119, -42.3120 },
        { 12.2405, -41.9651, -41.9652 },
        { 12.5992, -41.6060, -41.6062 },
        { 12.9684, -41.2340, -41.2344 },
        { 13.3484, -40.8487, -40.8491 },
        { 13.7395, -40.4494, -40.4499 },
        { 14.1421, -40.0357, -40.0362 },
        { 14.5565, -39.6070, -39.6076 },
        { 14.9831, -39.1632, -39.1637 },
        { 15.4221, -38.7040, -38.7045 },
        { 15.8740, -38.2293, -38.2298 },
        { 16.3392, -37.7394, -37.7398 },
        { 16.8179, -37.2344, -37.2348 },
        { 17.3107, -36.7148, -36.7152 },
        { 17.8180, -36.1815, -36.1817 },
        { 18.3401, -35.6351, -35.6352 },
        { 18.8775, -35.0768, -35.0769 },
        { 19.4306, -34.5078, -34.5078 },
        { 20.0000, -33.9295, -33.9294 },
        { 20.5860, -33.3434, -33.3432 },
        { 21.1893, -32.7510, -32.7509 },
        { 21.8102, -32.1541, -32.1539 },
        { 22.4492, -31.5543, -31.5541 },
        { 23.1071, -30.9533, -30.9531 },
        { 23.7841, -30.3527, -30.3525 },
        { 24.4811, -29.7540, -29.7538 },
        { 25.1984, -29.1587, -29.1586 },
        { 25.9368, -28.5682, -28.5681 },
        { 26.6968, -27.9835, -27.9835 },
        { 27.4791, -27.4058, -27.4058 },
        { 28.2843, -26.8359, -26.8360 },
        { 29.1131, -26.2747, -26.2748 },
        { 29.9661, -25.7229, -25.7230 },
        { 30.8442, -25.1811, -25.1812 },
        { 31.7480, -24.6500, -24.6501 },
        { 32.6783, -24.1302, -24.1303 },
        { 33.6359, -23.6224, -23.6225 },
        { 34.6215, -23.1274, -23.1274 },
        { 35.6359, -22.6458, -22.6458 },
        { 36.6802, -22.1786, -22.1785 },
        { 37.7550, -21.7263, -21.7262 },
        { 38.8613, -21.2896, -21.2895 },
        { 40.0000, -20.8688, -20.8687 },
        { 41.1721, -20.4639, -20.4639 },
        { 42.3785, -20.0746, -20.0746 },
        { 43.6203, -19.6999, -19.6999 },
        { 44.8985, -19.3385, -19.3386 },
        { 46.2141, -18.9889, -18.9889 },
        { 47.5683, -18.6492, -18.6493 },
        { 48.9621, -18.3180, -18.3181 },
        { 50.3968, -17.9942, -17.9942 },
        { 51.8736, -17.6771, -17.6771 },
        { 53.3936, -17.3672, -17.3671 },
        { 54.9581, -17.0652, -17.0651 },
        { 56.5685, -16.7722, -16.7721 },
        { 58.2261, -16.4891, -16.4891 },
        { 59.9323, -16.2163, -16.2163 },
        { 61.6884, -15.9531, -15.9531 },
        { 63.4960, -15.6981, -15.6981 },
        { 65.3566, -15.4498, -15.4498 },
        { 67.2717, -15.2068, -15.2068 },
        { 69.2429, -14.9688, -14.9688 },
        { 71.2719, -14.7368, -14.7367 },
        { 73.3603, -14.5120, -14.5120 },
        { 75.5099, -14.2954, -14.2954 },
        { 77.7226, -14.0863, -14.0863 },
        { 80.0000, -13.8818, -13.8818 },
        { 82.3442, -13.6780, -13.6780 },
        { 84.7570, -13.4716, -13.4716 },
        { 87.2406, -13.2622, -13.2621 },
        { 89.7970, -13.0524, -13.0524 },
        { 92.4282, -12.8471, -12.8471 },
        { 95.1366, -12.6501, -12.6502 },
        { 97.9243, -12.4619, -12.4619 },
        { 100.7937, -12.2786, -12.2786 },
        { 103.7472, -12.0942, -12.0942 },
        { 106.7872, -11.9039, -11.9039 },
        { 109.9163, -11.7063, -11.7063 },
        { 113.1371, -11.5052, -11.5052 },
        { 116.4523, -11.3072, -11.3071 },
        { 119.8646, -11.1176, -11.1176 },
        { 123.3769, -10.9366, -10.9366 },
        { 126.9921, -10.7579, -10.7579 },
        { 130.7132, -10.5729, -10.5728 },
        { 134.5434, -10.3772, -10.3772 },
        { 138.4858, -10.1732, -10.1732 },
        { 142.5438, -9.9656, -9.9656 },
        { 146.7206, -9.7595, -9.7595 },
        { 151.0199, -9.5616, -9.5622 },
        { 155.4451, -9.3774, -9.3807 },
        { 160.0000, -9.2032, -9.2126 },
        { 164.6884, -9.0259, -9.0457 },
        { 169.5141, -8.8380, -8.8705 },
        { 174.4812, -8.6432, -8.6890 },
        { 179.5939, -8.4468, -8.5056 },
        { 184.8564, -8.2490, -8.3207 },
        { 190.2731, -8.0556, -8.1400 },
        { 195.8486, -7.8793, -7.9790 },
        { 201.5874, -7.7207, -7.8440 },
        { 207.4943, -7.5634, -7.7206 },
        { 213.5744, -7.3973, -7.5939 },
        { 219.8326, -7.2273, -7.4637 },
        { 226.2742, -7.0558, -7.3318 },
        { 232.9045, -6.8826, -7.1979 },
        { 239.7291, -6.7102, -7.0639 },
        { 246.7537, -6.5439, -6.9285 },
        { 253.9842, -6.3685, -6.7667 },
        { 261.4265, -6.1630, -6.5631 },
        { 269.0869, -5.9448, -6.3448 },
        { 276.9717, -5.7251, -6.1251 },
        { 285.0876, -5.5052, -5.9052 },
        { 293.4413, -5.2839, -5.6839 },
        { 302.0398, -5.0629, -5.4630 },
        { 310.8902, -4.8582, -5.2534 },
        { 320.0000, -4.6776, -5.0426 },
        { 329.3767, -4.4862, -4.8003 },
        { 339.0282, -4.2890, -4.5511 },
        { 348.9625, -4.0908, -4.3020 },
        { 359.1879, -3.8911, -4.0526 },
        { 369.7129, -3.6905, -3.8036 },
        { 380.5463, -3.4886, -3.5542 },
        { 391.6971, -3.2924, -3.3137 },
        { 403.1747, -3.1423, -3.1432 },
        { 414.9887, -3.0073, -3.0073 },
        { 427.1488, -2.8684, -2.8684 },
        { 439.6652, -2.7277, -2.7278 },
        { 452.5483, -2.5853, -2.5853 },
        { 465.8090, -2.4410, -2.4410 },
        { 479.4583, -2.2949, -2.2949 },
        { 493.5075, -2.1504, -2.1510 },
        { 507.9683, -2.0114, -2.0330 },
        { 522.8529, -1.8512, -1.9113 },
        { 538.1737, -1.6883, -1.7870 },
        { 553.9434, -1.5237, -1.6610 },
        { 570.1752, -1.3575, -1.5331 },
        { 586.8826, -1.1897, -1.4034 },
        { 604.0796, -1.0203, -1.2718 },
        { 621.7804, -0.8527, -1.1404 },
        { 640.0000, -0.7422, -1.0121 },
        { 658.7534, -0.6457, -0.8656 },
        { 678.0564, -0.5474, -0.7173 },
        { 697.9249, -0.4474, -0.5673 },
        { 718.3757, -0.3456, -0.4156 },
        { 739.4257, -0.2424, -0.2626 },
        { 761.0926, -0.1522, -0.0789 },
        { 783.3943, -0.0570, 0.1592 },
        { 806.3495, -0.0002, 0.3360 },
        { 829.9773, 0.0000, 0.4470 },
        { 854.2975, -0.0000, 0.5601 },
        { 879.3303, -0.0000, 0.6750 },
        { 905.0967, 0.0000, 0.7917 },
        { 931.6180, 0.0000, 0.9101 },
        { 958.9165, -0.0000, 1.0304 },
        { 987.0149, 0.0001, 1.1525 },
        { 1015.9367, -0.0779, 1.1749 },
        { 1045.7059, -0.2254, 1.1277 },
        { 1076.3474, -0.3798, 1.0788 },
        { 1107.8868, -0.5417, 1.0283 },
        { 1140.3504, -0.7115, 0.9759 },
        { 1173.7652, -0.8899, 0.9217 },
        { 1208.1591, -1.0774, 0.8656 },
        { 1243.5609, -1.2701, 0.8090 },
        { 1280.0000, -1.1593, 0.8748 },
        { 1317.5069, -0.9866, 0.9674 },
        { 1356.1128, -0.8123, 1.0618 },
        { 1395.8499, -0.6365, 1.1578 },
        { 1436.7514, -0.4592, 1.2555 },
        { 1478.8515, -0.2803, 1.3550 },
        { 1522.1851, -0.0360, 1.3328 },
        { 1566.7885, 0.2847, 1.1960 },
        { 1612.6989, 0.6169, 1.1203 }
    };

    // Excitation at threshold, dB, against frequency (tvl2018 excitation_threshold_tvl): 3.63 dB from 500 Hz
    double thresholdExcitationDb (double hz)
    {
        static const double f[] = { 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500 };
        static const double e[] = { 28.18, 23.90, 19.20, 15.68, 12.67, 10.09, 8.08, 6.30, 5.30, 4.50, 3.63 };

        if (hz >= 500.0)
            return 3.63;

        // Linear, extrapolated below 50 Hz as the code does
        int i = 0;
        while (i < 9 && hz > f[i + 1])
            ++i;
        return e[i] + (e[i + 1] - e[i]) * (hz - f[i]) / (f[i + 1] - f[i]);
    }

    // Low-level gain of the cochlear amplifier against its gain at 500 Hz, dB (tvl2018 get_g_tvl)
    double gainDb (double hz)       { return 3.63 - thresholdExcitationDb (hz); }

    // tvl2018 get_a: A against G (dB), monotone cubic (pchip) interpolation of the code's table
    const double gToA[2][90] = {
        { -24.54531, -23.78397, -22.78169, -21.76854, -20.74442, -19.78305, -18.90431, -18.01605, -17.11816, -16.21055,
          -15.32375, -14.59341, -13.91727, -13.29726, -12.73537, -12.23364, -11.75255, -11.23866, -10.75136, -10.29164,
          -9.86051, -9.45902, -9.08823, -8.72191, -8.35715, -8.01199, -7.68715, -7.38338, -7.10145, -6.84213,
          -6.60623, -6.39458, -6.14589, -5.89392, -5.65071, -5.41661, -5.19198, -4.97718, -4.77258, -4.57857,
          -4.39555, -4.20148, -4.00538, -3.81442, -3.62882, -3.27454, -3.10633, -2.94438, -2.78894, -2.64027,
          -2.50042, -2.37015, -2.24820, -2.13487, -2.03046, -1.93531, -1.84973, -1.77405, -1.70863, -1.65382,
          -1.60997, -1.57745, -1.51786, -1.44522, -1.37466, -1.30624, -1.24006, -1.17621, -1.11478, -1.05587,
          -0.99956, -0.94596, -0.89518, -0.84731, -0.80246, -0.75663, -0.69834, -0.64029, -0.58251, -0.52501,
          -0.46783, -0.41099, -0.35451, -0.29842, -0.24274, -0.18750, -0.13273, -0.07845, -0.02470, 0.00000 },
        { 8.85200, 8.63150, 8.35840, 8.10120, 7.85850, 7.65258, 7.49124, 7.32853, 7.16458, 6.99954,
          6.83957, 6.70559, 6.58115, 6.46869, 6.36813, 6.27970, 6.19583, 6.10719, 6.02404, 5.94640,
          5.87876, 5.82490, 5.77551, 5.72719, 5.67939, 5.63443, 5.59236, 5.55322, 5.51708, 5.48399,
          5.45402, 5.42723, 5.39588, 5.36425, 5.33386, 5.30472, 5.27688, 5.25064, 5.22800, 5.20667,
          5.18660, 5.16539, 5.14401, 5.12326, 5.10314, 5.06490, 5.04681, 5.02944, 5.01280, 4.99693,
          4.98203, 4.96818, 4.95524, 4.94324, 4.93219, 4.92215, 4.91312, 4.90515, 4.89827, 4.89251,
          4.88790, 4.88449, 4.87824, 4.87063, 4.86324, 4.85609, 4.84918, 4.84252, 4.83611, 4.82998,
          4.82412, 4.81854, 4.81327, 4.80830, 4.80365, 4.79890, 4.79286, 4.78685, 4.78088, 4.77494,
          4.76904, 4.76318, 4.75736, 4.75159, 4.74586, 4.74019, 4.73456, 4.72899, 4.72349, 4.72096 } };

    // Monotone piecewise cubic Hermite (Fritsch-Carlson, as scipy's PchipInterpolator), extrapolated
    double pchip (const double* x, const double* y, int n, double at)
    {
        std::vector<double> h ((size_t) n - 1), d ((size_t) n - 1), m ((size_t) n);

        for (int i = 0; i < n - 1; ++i)
        {
            h[(size_t) i] = x[i + 1] - x[i];
            d[(size_t) i] = (y[i + 1] - y[i]) / h[(size_t) i];
        }

        for (int i = 1; i < n - 1; ++i)
        {
            const double a = d[(size_t) i - 1], b = d[(size_t) i];
            if (a * b <= 0.0)
                m[(size_t) i] = 0.0;
            else
            {
                const double w1 = 2.0 * h[(size_t) i] + h[(size_t) i - 1], w2 = h[(size_t) i] + 2.0 * h[(size_t) i - 1];
                m[(size_t) i] = (w1 + w2) / (w1 / a + w2 / b);
            }
        }

        // End slopes (scipy: three-point, shape preserving)
        const auto edge = [] (double h0, double h1, double d0, double d1)
        {
            double s = ((2.0 * h0 + h1) * d0 - h0 * d1) / (h0 + h1);
            if (s * d0 <= 0.0)
                s = 0.0;
            else if (d0 * d1 <= 0.0 && std::abs (s) > std::abs (3.0 * d0))
                s = 3.0 * d0;
            return s;
        };
        m[0] = edge (h[0], h[1], d[0], d[1]);
        m[(size_t) n - 1] = edge (h[(size_t) n - 2], h[(size_t) n - 3], d[(size_t) n - 2], d[(size_t) n - 3]);

        int i = 0;
        if (at <= x[0])
            i = 0;
        else if (at >= x[n - 1])
            i = n - 2;
        else
            while (i < n - 2 && at > x[i + 1])
                ++i;

        const double t = (at - x[i]) / h[(size_t) i], t2 = t * t, t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * y[i] + (t3 - 2 * t2 + t) * h[(size_t) i] * m[(size_t) i]
             + (-2 * t3 + 3 * t2) * y[i + 1] + (t3 - t2) * h[(size_t) i] * m[(size_t) i + 1];
    }

    double aOf (double hz)          { return pchip (gToA[0], gToA[1], 90, gainDb (hz)); }

    // tvl2018 get_alpha: linear in G (dB), extrapolated
    double alphaOf (double hz)
    {
        static const double g[] = { -25.0, -20.0, -15.0, -10.0, -5.0, 0.0 };
        static const double a[] = { 0.26692, 0.25016, 0.23679, 0.22228, 0.21055, 0.20000 };
        const double x = gainDb (hz);
        int i = 0;
        while (i < 4 && x > g[i + 1])
            ++i;
        return a[i] + (a[i + 1] - a[i]) * (x - g[i]) / (g[i + 1] - g[i]);
    }

    double pOf (double hz)          { return 4.0 * hz / MooreLoudness::erbHz (hz); }
    double weight (double p, double g)
    {
        g = std::abs (g);
        return (1.0 + p * g) * std::exp (-p * g);
    }

    // The per-filter constants, computed once
    struct Filters
    {
        std::array<double, MooreLoudness::numFilters> hz, p, g, a, alpha, threshold;

        Filters()
        {
            for (int i = 0; i < MooreLoudness::numFilters; ++i)
            {
                const double f = MooreLoudness::filterHz (i);
                hz[(size_t) i] = f;
                p[(size_t) i] = pOf (f);
                g[(size_t) i] = std::pow (10.0, gainDb (f) / 10.0);
                a[(size_t) i] = aOf (f);
                alpha[(size_t) i] = alphaOf (f);
                threshold[(size_t) i] = std::pow (10.0, thresholdExcitationDb (f) / 10.0);
            }
        }

        static const Filters& get()     { static const Filters f; return f; }
    };

    // From a per-millisecond coefficient to one over `seconds`
    double over (double perMs, double seconds)  { return 1.0 - std::pow (1.0 - perMs, seconds * 1000.0); }
}

double MooreLoudness::erbHz (double hz)         { return 24.673 * (0.004368 * hz + 1.0); }
double MooreLoudness::camToHz (double cam)      { return (std::pow (10.0, cam / 21.366) - 1.0) / 0.004368; }
double MooreLoudness::filterHz (int i)          { return camToHz (1.75 + 0.25 * i); }

double MooreLoudness::transferDb (double hz, bool diffuse)
{
    const int n = (int) (sizeof (transferTable) / sizeof (transferTable[0]));
    const double x = std::log2 (std::max (hz, 1.0) / transferTable[0].hz) * 24.0;
    const int i = std::clamp ((int) std::floor (x), 0, n - 2);
    const double t = std::clamp (x - i, 0.0, 1.0);
    const auto& lo = transferTable[i];
    const auto& hi = transferTable[i + 1];
    return diffuse ? lo.df + t * (hi.df - lo.df) : lo.ff + t * (hi.ff - lo.ff);
}

namespace
{
    // The excitation of `source` through auditory filters whose lower slopes are set by the level per ERB of `shapes`
    MooreLoudness::Pattern excitationWith (const std::vector<MooreLoudness::Component>& source, const std::vector<MooreLoudness::Component>& shapes,
                                           double highestHz = 1e9);
}

MooreLoudness::Pattern MooreLoudness::excitation (const std::vector<Component>& c, double highestHz)
{
    return excitationWith (c, c, highestHz);
}

namespace
{
MooreLoudness::Pattern excitationWith (const std::vector<MooreLoudness::Component>& source, const std::vector<MooreLoudness::Component>& c,
                                       double highestHz)
{
    using namespace MooreLoudness;
    const auto& filt = Filters::get();
    const size_t n = c.size();
    std::vector<double> intensity (n), perErb (n);

    for (size_t j = 0; j < n; ++j)
        intensity[j] = std::pow (10.0, c[j].levelDb / 10.0);

    // The level per ERB at each component, which sets the lower slope of the filters (tvl2018
    // input_level_per_erb): at component j, the sum over components i of their intensity
    // weighted by a filter of slope p (f_i) at g = (f_j - f_i) / f_i
    std::vector<double> sums (n, 0.0);

    for (size_t i = 0; i < n; ++i)
    {
        const double p = pOf (c[i].hz);

        for (size_t j = 0; j < n; ++j)
        {
            const double g = (c[j].hz - c[i].hz) / c[i].hz;
            if (g <= 4.0)
                sums[j] += weight (p, g) * intensity[i];
        }
    }

    for (size_t j = 0; j < n; ++j)
        perErb[j] = 10.0 * std::log10 (std::max (sums[j], 1e-300));

    // Output of each auditory filter (tvl2018 output_power_at_erb_numbers_025). The lower slope at a
    // component's frequency depends on the level per ERB there (of `shapes`); the source's components
    // are read through the same filters (at the shapes' frequencies, the nearest when they differ)
    Pattern e;
    e.fill (-100.0);
    const double p1000 = pOf (1000.0);
    std::vector<double> sourceLevel (source.size()), sourceIntensity (source.size());

    for (size_t j = 0; j < source.size(); ++j)
    {
        size_t near = 0;
        if (n > 0)
        {
            near = std::min (j, n - 1);
            if (std::abs (c[near].hz - source[j].hz) > 1e-6)
                for (size_t q = 0; q < n; ++q)
                    if (std::abs (c[q].hz - source[j].hz) < std::abs (c[near].hz - source[j].hz))
                        near = q;
        }
        sourceLevel[j] = n > 0 ? perErb[near] : source[j].levelDb;
        sourceIntensity[j] = std::pow (10.0, source[j].levelDb / 10.0);
    }

    for (int k = 0; k < numFilters && filt.hz[(size_t) k] <= highestHz; ++k)
    {
        const double fc = filt.hz[(size_t) k], pu = filt.p[(size_t) k];
        double sum = 0.0;

        for (size_t j = 0; j < source.size(); ++j)
        {
            const double g = (source[j].hz - fc) / fc;
            if (g > 4.0)
                continue;

            const double p = source[j].hz >= fc ? pu : pu - 0.35 * (pu / p1000) * (sourceLevel[j] - 51.0);
            sum += weight (p, g) * sourceIntensity[j];
        }

        e[(size_t) k] = 10.0 * std::log10 (std::max (sum, 1e-10));
    }

    return e;
}
}

MooreLoudness::ExcitationMap MooreLoudness::excitationMap (const std::vector<Component>& shapes, bool diffuse, double highestHz)
{
    // The same filters as excitationWith: the lower slope at a component set by the level per ERB there
    const auto& filt = Filters::get();
    const size_t n = shapes.size();
    ExcitationMap map;
    map.hz.resize (n);
    std::vector<double> transfer (n), intensity (n), perErb (n), sums (n, 0.0);

    for (size_t j = 0; j < n; ++j)
    {
        map.hz[j] = shapes[j].hz;
        transfer[j] = std::pow (10.0, transferDb (shapes[j].hz, diffuse) / 10.0);
        intensity[j] = std::pow (10.0, shapes[j].levelDb / 10.0) * transfer[j];
    }

    for (size_t i = 0; i < n; ++i)
    {
        const double p = pOf (shapes[i].hz);

        for (size_t j = 0; j < n; ++j)
        {
            const double g = (shapes[j].hz - shapes[i].hz) / shapes[i].hz;
            if (g <= 4.0)
                sums[j] += weight (p, g) * intensity[i];
        }
    }

    for (size_t j = 0; j < n; ++j)
        perErb[j] = 10.0 * std::log10 (std::max (sums[j], 1e-300));

    while (map.filters < numFilters && filt.hz[(size_t) map.filters] <= highestHz)
        ++map.filters;

    map.w.assign ((size_t) map.filters * n, 0.0);
    const double p1000 = pOf (1000.0);

    for (int k = 0; k < map.filters; ++k)
    {
        const double fc = filt.hz[(size_t) k], pu = filt.p[(size_t) k];

        for (size_t j = 0; j < n; ++j)
        {
            const double g = (shapes[j].hz - fc) / fc;
            if (g > 4.0)
                continue;

            const double p = shapes[j].hz >= fc ? pu : pu - 0.35 * (pu / p1000) * (perErb[j] - 51.0);
            map.w[(size_t) k * n + j] = weight (p, g) * transfer[j];
        }
    }

    return map;
}

MooreLoudness::Pattern MooreLoudness::excitationFrom (const ExcitationMap& map, const std::vector<double>& intensities)
{
    Pattern e;
    e.fill (-100.0);
    const size_t n = map.hz.size();

    for (int k = 0; k < map.filters; ++k)
    {
        double sum = 0.0;
        const double* w = &map.w[(size_t) k * n];

        for (size_t j = 0; j < n && j < intensities.size(); ++j)
            sum += w[j] * std::max (intensities[j], 0.0);

        e[(size_t) k] = 10.0 * std::log10 (std::max (sum, 1e-10));
    }

    return e;
}

double MooreLoudness::specificAt (int k, double excitationDb)
{
    const auto& filt = Filters::get();
    constexpr double c = 0.0631;
    const double e = std::pow (10.0, excitationDb / 10.0), thr = filt.threshold[(size_t) k];
    const double g = filt.g[(size_t) k], a = filt.a[(size_t) k], alpha = filt.alpha[(size_t) k];
    const double core = std::pow (g * e + a, alpha) - std::pow (a, alpha);

    if (e <= thr)
        return c * std::pow (2.0 * e / (e + thr), 1.5) * core;
    if (e < 1e10)
        return c * core;
    return c * std::pow (e / 1.0707, 0.2);
}

double MooreLoudness::thresholdDb (int k)       { return 10.0 * std::log10 (Filters::get().threshold[(size_t) std::clamp (k, 0, numFilters - 1)]); }

namespace
{
    // Specific loudness of each filter against its excitation, -100 .. 130 dB every 0.25 dB, for the inverse
    struct SpecificTable
    {
        static constexpr double lowDb = -100.0, stepDb = 0.25;
        static constexpr int size = 921;
        std::vector<std::array<double, size>> n;

        SpecificTable() : n ((size_t) MooreLoudness::numFilters)
        {
            for (int k = 0; k < MooreLoudness::numFilters; ++k)
            {
                for (int i = 0; i < size; ++i)
                    n[(size_t) k][(size_t) i] = MooreLoudness::specificAt (k, lowDb + stepDb * i);
                for (int i = 1; i < size; ++i)
                    n[(size_t) k][(size_t) i] = std::max (n[(size_t) k][(size_t) i], n[(size_t) k][(size_t) i - 1]);
            }
        }

        static const SpecificTable& get()   { static const SpecificTable t; return t; }
    };
}

double MooreLoudness::excitationFor (int k, double specific)
{
    const auto& t = SpecificTable::get().n[(size_t) std::clamp (k, 0, numFilters - 1)];
    const auto it = std::lower_bound (t.begin(), t.end(), specific);

    if (it == t.begin())
        return SpecificTable::lowDb;
    if (it == t.end())
        return SpecificTable::lowDb + SpecificTable::stepDb * (SpecificTable::size - 1);

    const int i = (int) (it - t.begin());
    const double a = t[(size_t) i - 1], b = t[(size_t) i];
    return SpecificTable::lowDb + SpecificTable::stepDb * ((i - 1) + (b > a ? (specific - a) / (b - a) : 0.0));
}

MooreLoudness::Pattern MooreLoudness::specificLoudness (const Pattern& excitationDb, int filters)
{
    Pattern n {};

    for (int k = 0; k < std::min (filters, numFilters); ++k)
        n[(size_t) k] = specificAt (k, excitationDb[(size_t) k]);

    return n;
}

MooreLoudness::Pattern MooreLoudness::specificLoudness (const Pattern& excitationDb)
{
    Pattern n {};

    for (int k = 0; k < numFilters; ++k)
        n[(size_t) k] = specificAt (k, excitationDb[(size_t) k]);

    return n;
}

MooreLoudness::Pattern MooreLoudness::excitationOf (const std::vector<Component>& soundField, bool diffuse, double highestHz)
{
    // Components more than 60 dB under the strongest, or under -30 dB SPL, are left out (tvl2018 signal_segment_to_spectrum)
    double strongest = -30.0;
    for (const auto& s : soundField)
        strongest = std::max (strongest, s.levelDb + transferDb (s.hz, diffuse));

    std::vector<Component> atCochlea;
    atCochlea.reserve (soundField.size());

    for (const auto& s : soundField)
    {
        const double level = s.levelDb + transferDb (s.hz, diffuse);
        if (s.hz > 0.0 && level > strongest - 60.0)
            atCochlea.push_back ({ s.hz, level });
    }

    if (atCochlea.empty())
    {
        Pattern none;
        none.fill (-100.0);
        return none;
    }

    return excitation (atCochlea, highestHz);
}

MooreLoudness::Pattern MooreLoudness::instantaneous (const std::vector<Component>& soundField, bool diffuse)
{
    if (soundField.empty())
        return {};
    return specificLoudness (excitationOf (soundField, diffuse));
}

double MooreLoudness::dioticLoudness (const Pattern& specific)
{
    // Binaural inhibition (Moore et al. 2016, eq. 6): the same pattern at both ears, ratio 1,
    // INH = 2 / (1 + sech (1)^1.5978); each ear's specific loudness divided by it, summed over
    // Cam (0.25 Cam steps: / 4), and over the two ears
    static const double inhibition = 2.0 / (1.0 + std::pow (1.0 / std::cosh (1.0), 1.5978));
    double sum = 0.0;

    for (double v : specific)
        sum += v;

    return 2.0 * sum / 4.0 / inhibition;
}

namespace
{
    // The loudness of the 1 kHz frontal tone against its level: the phon scale of this model
    struct PhonTable
    {
        static constexpr double lowDb = -10.0, stepDb = 0.05;
        static constexpr int size = 2601;       // -10 .. 120 dB SPL
        std::array<double, size> sone {};

        PhonTable()
        {
            for (int i = 0; i < size; ++i)
            {
                const double level = lowDb + stepDb * i;
                sone[(size_t) i] = MooreLoudness::dioticLoudness (MooreLoudness::instantaneous ({ { 1000.0, level } }, false));
            }

            for (int i = 1; i < size; ++i)
                sone[(size_t) i] = std::max (sone[(size_t) i], sone[(size_t) i - 1]);
        }

        static const PhonTable& get()   { static const PhonTable t; return t; }
    };
}

double MooreLoudness::phonOf (double s)
{
    const auto& t = PhonTable::get().sone;
    const auto it = std::lower_bound (t.begin(), t.end(), s);

    if (it == t.begin())
        return PhonTable::lowDb;
    if (it == t.end())
        return PhonTable::lowDb + PhonTable::stepDb * (PhonTable::size - 1);

    const int i = (int) (it - t.begin());
    const double a = t[(size_t) i - 1], b = t[(size_t) i];
    return PhonTable::lowDb + PhonTable::stepDb * ((i - 1) + (b > a ? (s - a) / (b - a) : 0.0));
}

double MooreLoudness::soneOf (double phon)
{
    const auto& t = PhonTable::get().sone;
    const double x = std::clamp ((phon - PhonTable::lowDb) / PhonTable::stepDb, 0.0, (double) PhonTable::size - 1.0001);
    const int i = (int) x;
    return t[(size_t) i] + (x - i) * (t[(size_t) i + 1] - t[(size_t) i]);
}

double MooreLoudness::maskingKDb (double hz)
{
    if (hz >= 1000.0)
        return -3.01;
    const double fl = std::log10 (std::max (hz, 20.0));
    return 317.075 - 418.886 * fl + 212.891 * fl * fl - 49.680 * fl * fl * fl + 4.468 * fl * fl * fl * fl;
}

double MooreLoudness::partialLoudness (const std::vector<Component>& mixField, const std::vector<Component>& backgroundField, bool diffuse,
                                       double targetShiftDb)
{
    const auto& filt = Filters::get();
    constexpr double c = 0.0631;        // the constant of this model (as specificAt)
    const double c2 = c / std::pow (1.0707, 0.2);

    const auto toCochlea = [&] (const std::vector<Component>& field)
    {
        std::vector<Component> out;
        out.reserve (field.size());
        for (const auto& s : field)
            if (s.hz > 0.0)
                out.push_back ({ s.hz, s.levelDb + transferDb (s.hz, diffuse) });
        return out;
    };

    const auto mix = toCochlea (mixField), background = toCochlea (backgroundField);
    if (mix.empty())
        return 0.0;

    // The filters shaped by the mix (Ward eq. 3.73), both patterns read through them
    const auto eMix = excitationWith (mix, mix, bassHighestFilterHz);
    const auto eBack = background.empty() ? Pattern {} : excitationWith (background, mix, bassHighestFilterHz);
    const double shift = std::pow (10.0, targetShiftDb / 10.0);
    double sum = 0.0;

    for (int k = 0; k < numFilters; ++k)
    {
        const double mixE = std::pow (10.0, eMix[(size_t) k] / 10.0);
        const double mask = background.empty() ? 0.0 : std::pow (10.0, eBack[(size_t) k] / 10.0);
        const double e = std::max (mixE - mask, 0.0) * shift;      // what the target adds
        if (e <= 0.0)
            continue;

        const double total = e + mask;
        const double thrQ = filt.threshold[(size_t) k];
        const double thrM = std::pow (10.0, maskingKDb (filt.hz[(size_t) k]) / 10.0) * mask + thrQ;     // Ward eq. 3.75
        const double g = filt.g[(size_t) k], a = filt.a[(size_t) k], alpha = filt.alpha[(size_t) k];
        const auto pw = [&] (double x) { return std::pow (g * x + a, alpha); };
        double n;

        if (total <= 1e10)
        {
            if (e >= thrM)          // eq. 3.77
                n = c * (pw (total) - std::pow (a, alpha)) - c * (pw (mask + thrM) - pw (thrQ)) * std::pow (thrM / e, 0.3);
            else                    // eq. 3.78
                n = c * std::pow (2.0 * e / (e + thrM), 1.5) * (pw (thrQ) - std::pow (a, alpha)) / (pw (mask + thrM) - pw (mask))
                      * (pw (total) - pw (mask));
        }
        else
        {
            const auto q = [] (double x) { return std::pow (x, 0.2); };
            if (e >= thrM)          // eq. 3.79, compressive (ANSI S3.4-2007)
                n = c2 * q (total) - c2 * (q (mask + thrM) - pw (thrQ) + std::pow (a, alpha)) * std::pow (thrM / e, 0.3);
            else                    // eq. 3.80
                n = c * std::pow (2.0 * e / (e + thrM), 1.5) * (pw (thrQ) - std::pow (a, alpha)) / (q (mask + thrM) - q (mask))
                      * (q (total) - q (mask));
        }

        sum += std::max (n, 0.0);
    }

    // Both ears, binaural inhibition of a diotic sound, as dioticLoudness
    static const double inhibition = 2.0 / (1.0 + std::pow (1.0 / std::cosh (1.0), 1.5978));
    return 2.0 * sum / 4.0 / inhibition;
}

double MooreLoudness::Ear::step (const Pattern& now, double seconds)
{
    if (! primed || seconds <= 0.0)
    {
        shortTerm = now;
        shortTermLoudness = dioticLoudness (shortTerm);
        longTerm = shortTermLoudness;
        primed = seconds > 0.0;
        return longTerm;
    }

    const double sa = over (stAttack, seconds), sr = over (stRelease, seconds);

    for (int k = 0; k < numFilters; ++k)
    {
        auto& s = shortTerm[(size_t) k];
        s += (now[(size_t) k] > s ? sa : sr) * (now[(size_t) k] - s);
    }

    shortTermLoudness = dioticLoudness (shortTerm);
    longTerm += (shortTermLoudness > longTerm ? over (ltAttack, seconds) : over (ltRelease, seconds)) * (shortTermLoudness - longTerm);
    return longTerm;
}

} // namespace subguard
