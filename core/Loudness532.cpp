// ISO 532-1:2017, method for stationary sounds: port of the normative program
// code of Annex A.4 (see Loudness532.h). The tables are copied as published,
// float literals included, so that the results match the reference program.

#include "Loudness532.h"

#include <algorithm>
#include <cmath>

namespace subguard
{
namespace
{
    constexpr int nLcbs = 3;            // lower critical bands made of several third-octave bands
    constexpr int nLcbBands = 11;       // third-octave bands for those (25 .. 250 Hz)
    constexpr int nCoreLoudness = 21;
    constexpr int nRapRanges = 8;
    constexpr int nRnsRanges = 18;
    constexpr int nCbRanges = 8;

    // Third-octave level ranges for the low-frequency corrections (RAP)
    const double RAP[nRapRanges] = { 45.f, 55.f, 65.f, 71.f, 80.f, 90.f, 100.f, 120.f };

    // Level reductions at low frequencies, equal-loudness contours, per range (DLL)
    const double DLL[nRapRanges][nLcbBands] = {
        { -32.f, -24.f, -16.f, -10.f, -5.f, 0.f, -7.f, -3.f, 0.f, -2.f, 0.f },
        { -29.f, -22.f, -15.f, -10.f, -4.f, 0.f, -7.f, -2.f, 0.f, -2.f, 0.f },
        { -27.f, -19.f, -14.f,  -9.f, -4.f, 0.f, -6.f, -2.f, 0.f, -2.f, 0.f },
        { -25.f, -17.f, -12.f,  -9.f, -3.f, 0.f, -5.f, -2.f, 0.f, -2.f, 0.f },
        { -23.f, -16.f, -11.f,  -7.f, -3.f, 0.f, -4.f, -1.f, 0.f, -1.f, 0.f },
        { -20.f, -14.f, -10.f,  -6.f, -3.f, 0.f, -4.f, -1.f, 0.f, -1.f, 0.f },
        { -18.f, -12.f,  -9.f,  -6.f, -2.f, 0.f, -3.f, -1.f, 0.f, -1.f, 0.f },
        { -15.f, -10.f,  -8.f,  -4.f, -2.f, 0.f, -3.f, -1.f, 0.f, -1.f, 0.f } };

    // Critical band level at the threshold in quiet (LTQ)
    const double LTQ[] = { 30.f, 18.f, 12.f, 8.f, 7.f, 6.f, 5.f, 4.f, 3.f, 3.f, 3.f, 3.f, 3.f, 3.f, 3.f, 3.f, 3.f, 3.f, 3.f, 3.f };

    // Ear's transmission (A0)
    const double A0[] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                          -0.5f, -1.6f, -3.2f, -5.4f, -5.6f, -4.0f, -1.5f, 2.0f, 5.0f, 12.0f };

    // Free against diffuse field (DDF)
    const double DDF[] = { 0.0f, 0.0f, 0.5f, 0.9f, 1.2f, 1.6f, 2.3f, 2.8f, 3.0f, 2.0f,
                           0.0f, -1.4f, -2.0f, -1.9f, -1.0f, 0.5f, 3.0f, 4.0f, 4.3f, 4.0f };

    // Third-octave against critical bandwidth (DCB)
    const double DCB[] = { -.25f, -0.6f, -0.8f, -0.8f, -0.5f, 0.0f, 0.5f, 1.1f, 1.5f, 1.7f,
                           1.8f, 1.8f, 1.7f, 1.6f, 1.4f, 1.2f, 0.8f, 0.5f, 0.0f, -0.5f };

    // Upper limits of the approximated critical bands, Bark (ZUP)
    const double ZUP[] = { 0.9f, 1.8f, 2.8f, 3.5f, 4.4f, 5.4f, 6.6f, 7.9f, 9.2f, 10.6f, 12.3f,
                           13.8f, 15.2f, 16.7f, 18.1f, 19.3f, 20.6f, 21.8f, 22.7f, 23.6f, 24.0f };

    // Specific loudness ranges for the upper slopes (RNS)
    const double RNS[] = { 21.5f, 18.0f, 15.1f, 11.5f, 9.0f, 6.1f, 4.4f, 3.1f, 2.13f, 1.36f,
                           0.82f, 0.42f, 0.30f, 0.22f, 0.15f, 0.10f, 0.035f, 0.0f };

    // Steepness of the upper slopes (USL)
    const double USL[nRnsRanges][nCbRanges] = {
        { 13.00f, 8.20f, 6.30f, 5.50f, 5.50f, 5.50f, 5.50f, 5.50f },
        { 9.00f, 7.50f, 6.00f, 5.10f, 4.50f, 4.50f, 4.50f, 4.50f },
        { 7.80f, 6.70f, 5.60f, 4.90f, 4.40f, 3.90f, 3.90f, 3.90f },
        { 6.20f, 5.40f, 4.60f, 4.00f, 3.50f, 3.20f, 3.20f, 3.20f },
        { 4.50f, 3.80f, 3.60f, 3.20f, 2.90f, 2.70f, 2.70f, 2.70f },
        { 3.70f, 3.00f, 2.80f, 2.35f, 2.20f, 2.20f, 2.20f, 2.20f },
        { 2.90f, 2.30f, 2.10f, 1.90f, 1.80f, 1.70f, 1.70f, 1.70f },
        { 2.40f, 1.70f, 1.50f, 1.35f, 1.30f, 1.30f, 1.30f, 1.30f },
        { 1.95f, 1.45f, 1.30f, 1.15f, 1.10f, 1.10f, 1.10f, 1.10f },
        { 1.50f, 1.20f, 0.94f, 0.86f, 0.82f, 0.82f, 0.82f, 0.82f },
        { 0.72f, 0.67f, 0.64f, 0.63f, 0.62f, 0.62f, 0.62f, 0.62f },
        { 0.59f, 0.53f, 0.51f, 0.50f, 0.42f, 0.42f, 0.42f, 0.42f },
        { 0.40f, 0.33f, 0.26f, 0.24f, 0.22f, 0.22f, 0.22f, 0.22f },
        { 0.27f, 0.21f, 0.20f, 0.18f, 0.17f, 0.17f, 0.17f, 0.17f },
        { 0.16f, 0.15f, 0.14f, 0.12f, 0.11f, 0.11f, 0.11f, 0.11f },
        { 0.12f, 0.11f, 0.10f, 0.08f, 0.08f, 0.08f, 0.08f, 0.08f },
        { 0.09f, 0.08f, 0.07f, 0.06f, 0.06f, 0.06f, 0.06f, 0.05f },
        { 0.06f, 0.05f, 0.03f, 0.02f, 0.02f, 0.02f, 0.02f, 0.02f } };
}

const std::array<double, Loudness532::numThirdOctaves>& Loudness532::centreHz()
{
    static const std::array<double, numThirdOctaves> hz { { 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630,
                                                            800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500 } };
    return hz;
}

double Loudness532::loudness (const std::array<double, numThirdOctaves>& levelsDb, bool diffuse, std::array<double, numBark>* specific)
{
    // f_corr_third_octave_intensities: equal-loudness corrections up to 250 Hz
    double intens[nLcbBands];

    for (int i = 0; i < nLcbBands; ++i)
    {
        int range = 0;

        while (levelsDb[(size_t) i] > RAP[range] - DLL[range][i] && range < nRapRanges - 1)
            ++range;

        intens[i] = std::pow (10.0, (levelsDb[(size_t) i] + DLL[range][i]) / 10.0);
    }

    // f_calc_lcbs: the three lowest critical bands, power sums of 25-80, 100-160 and 200-250 Hz
    double lcb[nLcbs] = {};

    for (int i = 0; i < 6; ++i)
        lcb[0] += intens[i];

    for (int i = 6; i < 9; ++i)
        lcb[1] += intens[i];

    for (int i = 9; i < nLcbBands; ++i)
        lcb[2] += intens[i];

    for (double& v : lcb)
        if (v > 0.0)
            v = 10.0 * std::log10 (v);

    // f_calc_core_loudness
    double core[nCoreLoudness] = {};

    for (int k = 0; k < nCoreLoudness - 1; ++k)
    {
        double le = k < nLcbs ? lcb[k] : levelsDb[(size_t) (k + 8)];
        le -= A0[k];

        if (diffuse)
            le += DDF[k];

        if (le > LTQ[k])
        {
            le -= DCB[k];
            const double s = .25;
            const double mp1 = .0635f * std::pow (10.0, 0.025 * LTQ[k]);
            const double mp2 = std::pow (1.0 - s + s * std::pow (10.0, 0.1 * (le - LTQ[k])), .25) - 1.0f;
            core[k] = std::max (0.0, mp1 * mp2);
        }
    }

    // f_corr_loudness: the run of the threshold in quiet within the lowest critical band
    {
        const double corr = 0.4f + 0.32f * std::pow (core[0], .2);

        if (corr < 1.0)
            core[0] *= corr;
    }

    // f_calc_slopes: specific loudness pattern with its upper slopes, and its area
    double total = 0.0, n1 = 0.0, z = 0.1f, z1 = 0.0, n2 = 0.0;
    int rns = 0, ns = 0;

    for (int k = 0; k < nCoreLoudness; ++k)
    {
        const double coreL = core[k];
        const double zup = ZUP[k] + .0001f;
        const int cbn = std::min (k - 1 < 0 ? 0 : k - 1, nCbRanges - 1);
        const int cbnIndex = k - 1 < 0 ? -1 : cbn;     // the reference code indexes USL[.][-1] never: n1 > core is false for k = 0
        bool next = false;

        do
        {
            double z2;

            if (n1 > coreL)
            {
                const double usl = USL[rns][cbnIndex < 0 ? 0 : cbnIndex];
                n2 = std::max (RNS[rns], coreL);
                double dz = (n1 - n2) / usl;
                z2 = z1 + dz;

                if (z2 > zup)
                {
                    next = true;
                    z2 = zup;
                    dz = z2 - z1;
                    n2 = n1 - dz * usl;
                }

                total += dz * (n1 + n2) / 2.0;
                double zk = z;

                for (; zk <= z2; zk = zk + 0.1f)
                {
                    if (specific != nullptr && ns < numBark)
                        (*specific)[(size_t) ns] = n1 - (zk - z1) * usl;

                    ++ns;
                }

                z = zk;
            }
            else
            {
                if (n1 < coreL)
                {
                    rns = 0;

                    while (rns < nRnsRanges && RNS[rns] >= coreL)
                        ++rns;
                }

                next = true;
                z2 = zup;
                n2 = coreL;
                total += n2 * (z2 - z1);
                double zk = z;

                while (zk <= z2)
                {
                    if (specific != nullptr && ns < numBark)
                        (*specific)[(size_t) ns] = n2;

                    ++ns;
                    zk = zk + 0.1f;
                }

                z = zk;
            }

            while (n2 <= RNS[rns] && rns < nRnsRanges - 1)
                ++rns;

            if (rns > nRnsRanges - 1)
                rns = nRnsRanges - 1;

            z1 = z2;
            n1 = n2;
        } while (! next);

        if (total < 0.0)
            total = 0.0;
    }

    return total;
}

double Loudness532::phonOf (double sone)
{
    if (sone < 1.0)
        return std::max (3.0, 40.0 * std::pow (sone + .0005, .35));

    return 10.0 * std::log (sone) / std::log (2.0) + 40.0;
}

} // namespace subguard
