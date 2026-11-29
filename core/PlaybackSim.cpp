#include "PlaybackSim.h"
#include "Verdict.h"
#include "Loudness532.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>

namespace subguard
{

namespace
{
    using cd = std::complex<double>;
    constexpr double pi = 3.14159265358979323846;
    constexpr double lfeLowPassHz = 120.0;
    constexpr double subHighPassHz = 25.0;     // SMPTE RP 2096-1 6: optional LFE high-pass below 25 Hz

    constexpr int numBassThirds = PlaybackSimulator::numBassThirds;

    int thirdOf (double hz)  { return PlaybackSimulator::bassThirdOf (hz); }


    constexpr double silencePower = 1e-19;      // mean per-bin power under which there is no bass at all
    constexpr int numBands = ChainResult::numBands;

    // Fourth-order Linkwitz-Riley low-pass (two cascaded Butterworth sections)
    cd lr4LowPass (double hz, double corner)
    {
        const double x = hz / corner;
        const cd section = 1.0 / cd (1.0 - x * x, std::sqrt (2.0) * x);
        return section * section;
    }

    // Low-pass plus high-pass of a Linkwitz-Riley crossover: flat magnitude,
    // phase turning by a full cycle through the crossover. This is what a bass
    // managed screen channel has become once subwoofer and satellite recombine.
    cd lr4AllPass (double hz, double corner)
    {
        const double x = hz / corner;
        return cd (1.0 - x * x, -std::sqrt (2.0) * x) / cd (1.0 - x * x, std::sqrt (2.0) * x);
    }

    // Eighth-order Butterworth low-pass: stand-in for an encoder's LFE filter
    cd encoderLowPass (double hz)
    {
        const cd s (0.0, hz / lfeLowPassHz);
        cd h (1.0, 0.0);

        for (int k = 1; k <= 8; ++k)
            h /= s - std::polar (1.0, pi * (2.0 * k + 7.0) / 16.0);

        return h;
    }

    struct Gains { cd screen, lfe; };

    Gains gainsFor (const ChainResult& chain, double hz, double lfeGain)
    {
        if (chain.kind == ChainResult::Kind::cinema)
        {
            cd lfe = lfeGain * (chain.inverted ? -1.0 : 1.0) * std::polar (1.0, -2.0 * pi * hz * chain.delayMs * 0.001);

            // The optional subwoofer high-pass under 25 Hz, 12 dB/octave (SMPTE RP 2096-1 6):
            // a second-order Butterworth high-pass, s^2 / (s^2 + sqrt 2 s + 1)
            if (chain.subHighPass)
            {
                const cd s (0.0, hz / subHighPassHz);
                lfe *= s * s / (s * s + std::sqrt (2.0) * s + 1.0);
            }

            return { 1.0, lfe };
        }

        cd lfe = lfeGain * lr4LowPass (hz, lfeLowPassHz);

        if (chain.encoderFilter)
            lfe *= encoderLowPass (hz);

        return { lr4AllPass (hz, chain.crossoverHz), lfe };
    }

    int bandOf (double hz)
    {
        for (int b = 0; b < numBands; ++b)
            if (hz >= PlaybackSimulator::bandLimits[b] && hz < PlaybackSimulator::bandLimits[b + 1])
                return b;

        return -1;
    }

    double limited (double ratio)
    {
        return std::clamp (10.0 * std::log10 (std::max (ratio, 1e-12)),
                           -PlaybackSimulator::changeLimitDb, PlaybackSimulator::changeLimitDb);
    }
}

//==============================================================================
// ISO 226:2023, normal equal-loudness-level contours, Formulas (1) and (2):
//
//   Lf = (10 / af) lg [ (4e-10)^(0.3 - af) (10^(0.03 LN) - 10^0.072) + 10^(af (Tf + LU) / 10) ] - LU
//   LN = (100 / 3) lg [ (10^(af (Lf + LU) / 10) - 10^(af (Tf + LU) / 10)) / (4e-10)^(0.3 - af) + 10^0.072 ]
//
// (0.3: the loudness exponent at 1 kHz; 0.072 = 0.3 x 2.4 dB / 10, the
// threshold at 1 kHz; 4e-10 = (20 uPa / 1 Pa)^2), with Table 1 of the
// standard (af, LU, Tf; Tf as in ISO 389-7:2019). Valid from 20 to 90 phon,
// informative below 20 phon. Between the preferred frequencies the three
// parameters are interpolated in log frequency. The 2023 edition differs
// from the 2003 one by up to 0.6 dB (ISO 226:2023, Note 3).
namespace
{
    struct Iso226Row { double hz, alpha, lu, tf; };

    constexpr Iso226Row iso226Table[] = { { 20.0,  0.635, -31.5, 78.1 }, { 25.0,  0.602, -27.2, 68.7 }, { 31.5, 0.569, -23.1, 59.5 },
                                          { 40.0,  0.537, -19.3, 51.1 }, { 50.0,  0.509, -16.1, 44.0 }, { 63.0, 0.482, -13.1, 37.5 },
                                          { 80.0,  0.456, -10.4, 31.5 }, { 100.0, 0.433, -8.2,  26.5 }, { 125.0, 0.412, -6.3, 22.1 } };

    Iso226Row iso226At (double hz)
    {
        const int last = (int) (sizeof (iso226Table) / sizeof (iso226Table[0])) - 1;
        hz = std::clamp (hz, iso226Table[0].hz, iso226Table[last].hz);

        for (int i = 0; i < last; ++i)
        {
            const auto& a = iso226Table[i];
            const auto& b = iso226Table[i + 1];

            if (hz <= b.hz)
            {
                const double u = std::log (hz / a.hz) / std::log (b.hz / a.hz);
                return { hz, a.alpha + (b.alpha - a.alpha) * u, a.lu + (b.lu - a.lu) * u, a.tf + (b.tf - a.tf) * u };
            }
        }

        return iso226Table[last];
    }

    constexpr double iso226Reference = 4e-10;       // (p0 / 1 Pa)^2, p0 = 20 uPa
}

double PlaybackSimulator::iso226Spl (double hz, double phon)
{
    const auto r = iso226At (hz);
    const double inner = std::pow (iso226Reference, 0.3 - r.alpha) * (std::pow (10.0, 0.03 * phon) - std::pow (10.0, 0.072))
                       + std::pow (10.0, r.alpha * (r.tf + r.lu) / 10.0);
    return 10.0 / r.alpha * std::log10 (inner) - r.lu;
}

double PlaybackSimulator::iso226Phon (double hz, double splDb)
{
    const auto r = iso226At (hz);
    const double inner = (std::pow (10.0, r.alpha * (splDb + r.lu) / 10.0) - std::pow (10.0, r.alpha * (r.tf + r.lu) / 10.0))
                           / std::pow (iso226Reference, 0.3 - r.alpha)
                       + std::pow (10.0, 0.072);
    return inner > 0.0 ? 100.0 / 3.0 * std::log10 (inner) : -100.0;      // far below the threshold of hearing
}

namespace
{
    // ISO 532-1:2017, loudness N (sone) against loudness level LN (phon)
    double soneOf (double phon)  { return phon >= 40.0 ? std::pow (2.0, (phon - 40.0) / 10.0) : std::pow (phon / 40.0, 1.0 / 0.35) - 0.0005; }
    double phonOf (double sone)  { return sone >= 1.0 ? 40.0 + 10.0 * std::log2 (sone) : 40.0 * std::pow (sone + 0.0005, 0.35); }
}

int PlaybackSimulator::bassThirdOf (double hz)
{
    for (int k = 0; k < numBassThirds; ++k)
    {
        const double centre = Loudness532::centreHz()[(size_t) k];

        if (hz >= centre * std::pow (2.0, -1.0 / 6.0) && hz < centre * std::pow (2.0, 1.0 / 6.0))
            return k;
    }

    return -1;
}

std::array<double, 28> PlaybackSimulator::bassThirdLevels (const double* powers, const double* weights, double windowSeconds,
                                                           double listeningLevelDbC, double shiftDb)
{
    std::array<double, Loudness532::numThirdOctaves> levels;
    levels.fill (-100.0);

    for (int k = 0; k < numBassThirds; ++k)
    {
        if (weights[k] <= 0.0 || powers[k] <= 0.0)
            continue;

        // As splOf: mean power density over the part of the band analysed (20-120 Hz), Hann window
        const double centre = Loudness532::centreHz()[(size_t) k];
        const double lo = std::max (centre * std::pow (2.0, -1.0 / 6.0), bandLimits[0]);
        const double hi = std::min (centre * std::pow (2.0, 1.0 / 6.0), bandLimits[ChainResult::numBands]);
        const double rms = powers[k] / weights[k] * (hi - lo) * windowSeconds / 3.0;
        levels[(size_t) k] = listeningLevelDbC + (10.0 * std::log10 (rms + 1e-30) - referenceDbfs) + shiftDb;
    }

    return levels;
}

double PlaybackSimulator::expandedUncertaintyDb (int band, bool absoluteLevel)
{
    const double u = measurementUncertaintyDb[std::clamp (band, 0, ChainResult::numBands - 1)];
    return coverageFactor * (absoluteLevel ? std::sqrt (u * u + calibrationUncertaintyDb * calibrationUncertaintyDb) : u);
}

double PlaybackSimulator::bandScore (double changeDb, double toleranceDb, double doublingDb)
{
    const double size = std::abs (changeDb), tol = std::max (toleranceDb, 1e-6);

    if (size <= tol)
        return 100.0 - 50.0 * size / tol;

    return 50.0 * std::max (0.0, 1.0 - (size - tol) / std::max (doublingDb, 0.1));
}

double PlaybackSimulator::zwickerScore (double sone, double referenceSone, double toleranceUp, double toleranceDown, double& ratio)
{
    ratio = (sone + 1e-9) / (referenceSone + 1e-9);

    if (referenceSone < 1e-4 && sone < 1e-4)
        return 100.0;

    const double doublings = std::log2 (ratio), size = std::abs (doublings);
    const double tol = std::max (doublings >= 0.0 ? toleranceUp : toleranceDown, 1e-6);
    return size <= tol ? 100.0 - 50.0 * size / tol : 50.0 * std::max (0.0, 1.0 - (size - tol));
}

double PlaybackSimulator::rateChange (double changeDb, double toleranceDb, double doublingDb)
{
    return std::clamp ((std::abs (changeDb) - toleranceDb) / std::max (doublingDb, 0.1), 0.0, 1.0);
}

double PlaybackSimulator::zwickerRating (double sone, double referenceSone, double toleranceUp, double toleranceDown, double& ratio)
{
    ratio = (sone + 1e-9) / (referenceSone + 1e-9);

    if (referenceSone < 1e-4 && sone < 1e-4)
        return 0.0;

    // What goes beyond the tolerance, in doublings of loudness: 0 within it, 1 a doubling past it
    const double doublings = std::log2 (ratio);
    const double allowed = doublings >= 0.0 ? toleranceUp : toleranceDown;
    return std::clamp (std::abs (doublings) - allowed, 0.0, 1.0);
}

double PlaybackSimulator::zwickerReference (const double* powers, const double* weights, double windowSeconds, double listeningLevelDbC,
                                            double toleranceDb, double& toleranceUp, double& toleranceDown)
{
    const double reference = Loudness532::loudness (bassThirdLevels (powers, weights, windowSeconds, listeningLevelDbC, 0.0), true);
    const double up = Loudness532::loudness (bassThirdLevels (powers, weights, windowSeconds, listeningLevelDbC, toleranceDb), true);
    const double down = Loudness532::loudness (bassThirdLevels (powers, weights, windowSeconds, listeningLevelDbC, -toleranceDb), true);
    toleranceUp = std::log2 ((up + 1e-9) / (reference + 1e-9));
    toleranceDown = std::log2 ((reference + 1e-9) / (down + 1e-9));
    return reference;
}

double PlaybackSimulator::loudnessDoublingDb (double hz, double phon)
{
    const double at = std::clamp (phon, 10.0, 80.0);
    return iso226Spl (hz, phonOf (2.0 * soneOf (at))) - iso226Spl (hz, at);
}

double PlaybackSimulator::hearingThresholdDb (double hz)
{
    return iso226At (hz).tf;
}

double PlaybackSimulator::audibleShare (double hz, double splDb, double spreadDb)
{
    // Normal distribution of thresholds: the share whose threshold lies under splDb
    const double z = (splDb - hearingThresholdDb (hz)) / std::max (spreadDb, 0.1);
    return 0.5 * std::erfc (-z / std::sqrt (2.0));
}

//==============================================================================
double Translation::audibleAt (int band, double shiftDb, double spreadDb, bool enabled) const
{
    if (! enabled)
        return 1.0;

    const auto& profile = audibilityProfile[(size_t) band];
    double heard = 0.0, total = 0.0;

    for (const auto& p : profile)
    {
        heard += p.weight * PlaybackSimulator::audibleShare (p.hz, p.levelDb + shiftDb, spreadDb);
        total += p.weight;
    }

    // No reference bass in the band: the whole band against the threshold at its centre
    if (total <= 0.0)
        return PlaybackSimulator::audibleShare (PlaybackSimulator::bandCentreHz[band], bandSplDb[(size_t) band] + shiftDb, spreadDb);

    return heard / total;
}

namespace
{
    // The other systems. Each is a set of legs (gains of L, C, R and the LFE); summed legs add in the air
    // (subwoofers, speakers close together), separate legs are heard apart (the two ears on headphones).
    // A high-pass of the given order and corner then stands for what the speakers keep of the bass.
    constexpr double minus3 = 0.70710678118654752;      // 1 / sqrt 2: C into each side (ITU-R BS.775)
    constexpr int nc = 4;                               // L, C, R, LFE

    struct OtherSpec
    {
        const char *name, *shortName, *description;
        std::vector<std::array<cd, nc>> legs;
        bool separate;          // legs heard apart (headphones) rather than summed
        double highPassHz;      // 0: none
        int highPassOrder;
    };

    const std::vector<OtherSpec>& otherSpecs()
    {
        const std::array<cd, nc> lo { { 1.0, minus3, 0.0, 0.0 } }, ro { { 0.0, minus3, 1.0, 0.0 } }, lfe { { 0.0, 0.0, 0.0, 1.0 } };

        static const std::vector<OtherSpec> specs = {
            { "Other system: stereo PA, subwoofers on L + R, no LFE", "Stereo PA",
              "A stereo fold-down (Lo = L + 0.71 C, Ro alike, the LFE left out) on a PA whose subwoofers play Lo + Ro, as at a show or in a shop",
              { lo, ro }, false, 0.0, 0 },
            { "Other system: 5.1 on a PA, subwoofers on L + R + LFE", "5.1 PA + LFE",
              "The mix on a PA whose processor feeds the subwoofers the fold-down and the LFE (+10 dB), as at an event",
              { lo, ro, lfe }, false, 0.0, 0 },
            { "Other system: small speakers, no subwoofer", "Small speakers",
              "The stereo fold-down on small speakers that roll off under 60 Hz (12 dB per octave), no subwoofer, no LFE",
              { lo, ro }, false, 60.0, 2 },
            { "Other system: headphones, stereo fold-down", "Headphones",
              "The stereo fold-down on headphones: each ear on its own, so nothing of L against R cancels; no LFE",
              { lo, ro }, true, 0.0, 0 },
            { "Other system: TV speakers", "TV",
              "The stereo fold-down on a flat TV's speakers, rolling off under 100 Hz (12 dB per octave), no LFE",
              { lo, ro }, false, 100.0, 2 },
            { "Other system: laptop or tablet", "Laptop",
              "The stereo fold-down on a laptop's speakers, rolling off under 150 Hz (24 dB per octave), no LFE",
              { lo, ro }, false, 150.0, 4 },
        };

        return specs;
    }
}

const char* PlaybackSimulator::otherSystemName (int which)
{
    return which >= 0 && which < numOtherSystems ? otherSpecs()[(size_t) which].name : "";
}

const char* PlaybackSimulator::otherSystemShortName (int which)
{
    return which >= 0 && which < numOtherSystems ? otherSpecs()[(size_t) which].shortName : "";
}

const char* PlaybackSimulator::otherSystemDescription (int which)
{
    return which >= 0 && which < numOtherSystems ? otherSpecs()[(size_t) which].description : "";
}

void PlaybackSimulator::computeOthers (const Analysis& a, Translation& t, Level level, double lfeGain,
                                       const double* approved, double approvedTotal, const double* doubling) const
{
    const auto& m = a.matrix;
    const auto n = a.grid.size();

    if (m.cLC.size() != n || m.cLLfe.size() != n)
        return;

    const double tolerance = tuning.toleranceDb[(size_t) level];

    // Cross-spectra as measured, chance coincidences included (as for the LFE)
    const auto shrunk = [] (cd c, double, double, size_t, bool) { return c; };

    // Per band: the screen as summed (cancellations in), the same without its
    // cancellations, and each pair's cancellation
    double summed[numBands] = {}, uncancelled[numBands] = {}, pairLoss[numBands][3] = {};
    std::vector<std::array<cd, 16>> spectra (n);        // L, C, R, LFE as heard: S_ab

    for (size_t g = 0; g < n; ++g)
    {
        const double p[4] = { m.pL[g], m.pC[g], m.pR[g], lfeGain * lfeGain * m.pLfe[g] };
        auto& S = spectra[g];

        for (int i = 0; i < 4; ++i)
            S[(size_t) (i * 4 + i)] = p[i];

        const cd lc = shrunk (m.cLC[g], p[0], p[1], g, true), lr = shrunk (m.cLR[g], p[0], p[2], g, true), cr = shrunk (m.cCR[g], p[1], p[2], g, true);
        const cd le = lfeGain * shrunk (m.cLLfe[g], p[0], m.pLfe[g], g, false), ce = lfeGain * shrunk (m.cCLfe[g], p[1], m.pLfe[g], g, false),
                 re = lfeGain * shrunk (m.cRLfe[g], p[2], m.pLfe[g], g, false);
        struct Cross { cd value; int i, j; };
        const Cross crosses[6] = { { lc, 0, 1 }, { lr, 0, 2 }, { cr, 1, 2 }, { le, 0, 3 }, { ce, 1, 3 }, { re, 2, 3 } };

        for (const auto& x : crosses)
        {
            S[(size_t) (x.i * 4 + x.j)] = x.value;
            S[(size_t) (x.j * 4 + x.i)] = std::conj (x.value);
        }

        const double hz = a.grid[g];
        const int b = bandOf (hz);

        if (b < 0)
            continue;

        const double screenDiag = p[0] + p[1] + p[2];
        const double pairs[3] = { 2.0 * lr.real(), 2.0 * lc.real(), 2.0 * cr.real() };     // L/R, L/C, C/R
        summed[b] += hz * std::max (0.0, screenDiag + pairs[0] + pairs[1] + pairs[2]);
        uncancelled[b] += hz * (screenDiag + std::max (0.0, pairs[0]) + std::max (0.0, pairs[1]) + std::max (0.0, pairs[2]));

        for (int k = 0; k < 3; ++k)
            pairLoss[b][k] += hz * std::min (0.0, pairs[k]);
    }

    // The opposition of phase, band by band, and where it is worst
    t.antiphaseWorstDb = 0.0;
    t.antiphasePair = -1;

    for (int b = 0; b < numBands; ++b)
    {
        t.antiphaseDb[(size_t) b] = uncancelled[b] > 1e-6 * (approvedTotal + 1e-60) ? std::min (0.0, limited ((summed[b] + 1e-60) / uncancelled[b])) : 0.0;

        if (t.antiphaseDb[(size_t) b] < t.antiphaseWorstDb)
        {
            t.antiphaseWorstDb = t.antiphaseDb[(size_t) b];
            t.antiphaseWorstHz = bandCentreHz[b];
            t.antiphasePair = (int) (std::min_element (pairLoss[b], pairLoss[b] + 3) - pairLoss[b]);
        }
    }

    // The other systems, against the same legs with nothing cancelled: each (leg, channel) a contributor
    // at its gain, crosses kept only where they add. The fold-down's own level (C at -3 dB on both sides
    // gives C back at 0 dB) is not a fault; what cancels, and what the speakers cannot play, is.
    for (int which = 0; which < numOtherSystems; ++which)
    {
        const auto& spec = otherSpecs()[(size_t) which];
        ChainResult chain;
        chain.kind = ChainResult::Kind::other;
        chain.other = which;
        chain.name = spec.name;
        chain.weight = 1.0;
        double band[numBands] = {}, reference[numBands] = {}, total = 0.0, referenceTotal = 0.0;
        double thirds[numBassThirds] = {}, referenceThirds[numBassThirds] = {}, thirdWeight[numBassThirds] = {};

        for (size_t g = 0; g < n; ++g)
        {
            const double hz = a.grid[g];
            const int b = bandOf (hz);

            if (b < 0)
                continue;

            // What the speakers keep: a Butterworth high-pass, magnitude only (every leg goes through the same one)
            double keep = 1.0;

            if (spec.highPassHz > 0.0)
            {
                const double x = std::pow (hz / spec.highPassHz, spec.highPassOrder);
                keep = x * x / (1.0 + x * x);       // power
            }

            const auto& S = spectra[g];
            double power = 0.0, uncancelledHere = 0.0;

            // Outputs: one sum of every leg, or each leg on its own
            const size_t outputs = spec.separate ? spec.legs.size() : 1;

            for (size_t o = 0; o < outputs; ++o)
            {
                const size_t firstLeg = spec.separate ? o : 0, lastLeg = spec.separate ? o + 1 : spec.legs.size();
                std::array<cd, nc> sum {};

                for (size_t k = firstLeg; k < lastLeg; ++k)
                    for (int i = 0; i < nc; ++i)
                        sum[(size_t) i] += spec.legs[k][(size_t) i];

                for (int i = 0; i < nc; ++i)
                    for (int jj = 0; jj < nc; ++jj)
                        power += (sum[(size_t) i] * std::conj (sum[(size_t) jj]) * S[(size_t) (i * nc + jj)]).real();

                // The reference: every contributor of this output, crosses only where they add
                for (size_t k = firstLeg; k < lastLeg; ++k)
                    for (size_t l = firstLeg; l < lastLeg; ++l)
                        for (int i = 0; i < nc; ++i)
                            for (int jj = 0; jj < nc; ++jj)
                            {
                                const double weight = std::abs (spec.legs[k][(size_t) i]) * std::abs (spec.legs[l][(size_t) jj]);

                                if (weight <= 0.0)
                                    continue;

                                const double sij = S[(size_t) (i * nc + jj)].real();
                                uncancelledHere += weight * (k == l && i == jj ? sij : std::max (0.0, sij));
                            }
            }

            power *= keep;
            band[b] += hz * std::max (0.0, power);
            reference[b] += hz * uncancelledHere;
            total += hz * std::max (0.0, power);
            referenceTotal += hz * uncancelledHere;

            if (const int k = thirdOf (hz); k >= 0)
            {
                thirds[k] += hz * std::max (0.0, power);
                referenceThirds[k] += hz * uncancelledHere;
                thirdWeight[k] += hz;
            }
        }

        // Rated as the playback systems: band by band, the tolerance, a doubling of loudness for the full penalty,
        // each band by its share of the heard reference
        chain.changeDb = limited ((total + 1e-60) / (referenceTotal + 1e-60));
        double heardTotal = 0.0, heardBand[numBands] = {};
        bool anyBand = false;

        for (int b = 0; b < numBands; ++b)
        {
            heardBand[b] = reference[b] * t.bandAudible[(size_t) b];
            heardTotal += heardBand[b];
        }

        for (int b = 0; b < numBands; ++b)
        {
            if (reference[b] <= 1e-6 * (referenceTotal + 1e-60))
                continue;

            chain.bandChangeDb[(size_t) b] = limited ((band[b] + 1e-60) / reference[b]);
            const bool first = ! anyBand;
            anyBand = true;
            chain.minChangeDb = first ? chain.bandChangeDb[(size_t) b] : std::min (chain.minChangeDb, chain.bandChangeDb[(size_t) b]);
            chain.maxChangeDb = first ? chain.bandChangeDb[(size_t) b] : std::max (chain.maxChangeDb, chain.bandChangeDb[(size_t) b]);
            const double rated = rateChange (chain.bandChangeDb[(size_t) b], tolerance, doubling[b]);
            chain.bandRated[(size_t) b] = rated;
            chain.penalty += heardBand[b] / (heardTotal + 1e-60) * rated;
        }

        double heardAtAll = 0.0;

        for (double v : t.bandAudible)
            heardAtAll = std::max (heardAtAll, v);

        // Zwicker model: the whole bass by its loudness, against the same legs with nothing cancelled
        if (tuning.zwicker)
        {
            const auto levels = [&] (const double* p, double shift) { return bassThirdLevels (p, thirdWeight, a.windowSeconds, tuning.listeningLevelDbC, shift); };
            const double ref = Loudness532::loudness (levels (referenceThirds, 0.0), true);
            const double up = std::log2 ((Loudness532::loudness (levels (referenceThirds, tolerance), true) + 1e-9) / (ref + 1e-9));
            const double down = std::log2 ((ref + 1e-9) / (Loudness532::loudness (levels (referenceThirds, -tolerance), true) + 1e-9));
            chain.penalty = zwickerRating (Loudness532::loudness (levels (thirds, 0.0), true), ref, up, down, chain.loudnessRatio);
        }

        chain.penalty = std::min (chain.penalty, 1.0) * heardAtAll;
        t.others.push_back (chain);
    }

    (void) approved;
}

Translation PlaybackSimulator::compute (const Analysis& a, Level level, double lfeGainDb) const
{
    Translation t;
    const double tolerance = tuning.toleranceDb[(size_t) level];

    const auto& m = a.matrix;
    const auto n = a.grid.size();

    if (n == 0 || m.pF.size() != n)
        return t;

    // The LFE as it is played: 10 dB up in a cinema (SMPTE RP 200), or as recorded
    const double lfeGain2 = std::pow (10.0, lfeGainDb / 10.0), lfeGain = std::sqrt (lfeGain2);

    // The cross term as measured, chance coincidences included: two unrelated
    // sounds sharing the same bass frequencies do interfere over the window,
    // and that interference is what each system changes. Nothing is taken out,
    // so the simulation is what the time domain gives (checked by the tests).
    const std::vector<cd>& cFL = m.cFLfe;

    // The systems and their weights
    for (int pol = 0; pol < 2; ++pol)
        for (int d = 0; d < 5; ++d)
        {
            ChainResult c;
            c.kind = ChainResult::Kind::cinema;
            c.delayMs = delaySteps[d];
            c.inverted = pol == 1;
            c.weight = c.delayMs < 0.0 ? tuning.earlyRelevance : (c.delayMs > 0.0 ? tuning.lateRelevance : 1.0);
            char text[96];
            if (c.delayMs < 0.0 || c.delayMs > 0.0)
                std::snprintf (text, sizeof (text), "cinema, sub %+.1f m (%+.1f ms)%s", c.delayMs * 0.001 * speedOfSound, c.delayMs,
                               c.inverted ? ", inverted" : "");
            else
                std::snprintf (text, sizeof (text), "cinema, sub in place%s", c.inverted ? ", inverted" : "");
            c.name = text;
            t.chains.push_back (c);
        }

    // No system with the optional subwoofer high-pass under 25 Hz (RP 2096-1): what a cinema cuts is
    // not the mix's doing, and no mix can prevent it (the filter stays available, subHighPass).

    for (bool encoder : { false, true })
        for (double corner : { 60.0, 80.0, 100.0 })
        {
            ChainResult c;
            c.kind = ChainResult::Kind::bassManaged;
            c.crossoverHz = corner;
            c.encoderFilter = encoder;
            c.weight = homeRelevance;
            c.name = "bass managed " + std::to_string ((int) corner) + " Hz" + (encoder ? ", encoder filter" : "");
            t.chains.push_back (c);
        }

    {
        ChainResult c;
        c.kind = ChainResult::Kind::stereo;
        c.weight = 0.0;     // rated apart, as the dependence on the LFE
        c.name = "stereo downmix without LFE";
        t.chains.push_back (c);
    }

    // Reference: screen plus LFE 10 dB up, on time and in polarity. The grid
    // is logarithmic, so each point stands for a width proportional to its
    // frequency.
    double reference[numBands] = {}, referenceTotal = 0.0, weightTotal = 0.0, bandWeight[numBands] = {};
    double screenTotal = 0.0, lfeTotal = 0.0, screenChannels = 0.0, screenBand[numBands] = {}, lfeBand[numBands] = {};
    std::vector<double> referencePower (n, 0.0);

    for (size_t g = 0; g < n; ++g)
        referencePower[g] = std::max (0.0, m.pF[g] + lfeGain2 * m.pLfe[g] + 2.0 * lfeGain * cFL[g].real());

    for (size_t g = 0; g < n; ++g)
    {
        const double hz = a.grid[g];
        const int b = bandOf (hz);

        if (b < 0)
            continue;

        const double lfe = lfeGain2 * m.pLfe[g];
        const double power = referencePower[g];
        screenBand[b] += hz * m.pF[g];
        lfeBand[b] += hz * lfe;
        reference[b] += hz * power;
        bandWeight[b] += hz;
        referenceTotal += hz * power;
        weightTotal += hz;
        screenTotal += hz * m.pF[g];
        screenChannels += hz * (m.pL[g] + m.pC[g] + m.pR[g]);
        lfeTotal += hz * lfe;
    }

    // Bass is there if any channel carries it: a screen whose channels cancel in their sum
    // (L and R in opposition) still has bass, which any other summing will lose
    t.hasBass = weightTotal > 0.0 && (std::max (screenTotal, screenChannels) + lfeTotal) / weightTotal > silencePower;

    if (! t.hasBass)
    {
        for (auto& e : ears)
            e.reset();      // silence: the ear starts again with the next sound
        for (auto& e : levelEars)
            e.reset();
        return t;
    }

    t.lfeShare = lfeTotal / (lfeTotal + screenTotal + 1e-60);
    t.lfeBalanceDb = std::clamp (10.0 * std::log10 ((lfeTotal + 1e-60) / (screenTotal + 1e-60)), -60.0, 60.0);

    // From level to loudness. The reference bass of each band has an RMS
    // level in dBFS; the listening level says what sound pressure that is
    // (the calibration signal, -20 dBFS RMS in one screen channel, gives the
    // chosen dB(C)); ISO 226 gives its loudness level in phon, and how many
    // dB take it 10 phon up, i.e. double its loudness. The standard runs
    // from 20 to 90 phon: the level is kept within 20..80 for that step.
    double doubling[numBands];

    // Sound pressure level of a band from its summed power (same units as reference[b])
    const auto splOf = [&] (int b, double bandPower)
    {
        const double meanPower = bandWeight[b] > 0.0 ? bandPower / bandWeight[b] : 0.0;
        const double rms = meanPower * (bandLimits[b + 1] - bandLimits[b]) * a.windowSeconds / 3.0;    // Hann window
        return tuning.listeningLevelDbC + (10.0 * std::log10 (rms + 1e-30) - referenceDbfs);
    };

    double lfeHeardSum[numBands] = {}, lfeHeardWeight[numBands] = {};

    // Audibility point by point. At each grid point, the level of the
    // reference over one auditory filter around it (ERB, Glasberg & Moore
    // 1990: 24.7 (4.37 f / 1000 + 1) Hz, 27 Hz at 25 Hz), against the
    // threshold at that frequency; a band's audibility is the share of its
    // power above threshold. A band at another level (a playback system, a
    // seat) is the same profile moved by the difference.
    for (size_t g = 0; g < n; ++g)
    {
        const double hz = a.grid[g];
        const int b = bandOf (hz);

        if (b < 0)
            continue;

        const double erb = 24.7 * (4.37 * hz / 1000.0 + 1.0);
        double sum = 0.0, weight = 0.0;

        for (size_t k = 0; k < n; ++k)
            if (std::abs (a.grid[k] - hz) <= 0.5 * erb)
            {
                sum += a.grid[k] * referencePower[k];
                weight += a.grid[k];
            }

        const double rms = (weight > 0.0 ? sum / weight : 0.0) * erb * a.windowSeconds / 3.0;     // Hann window
        const double level = tuning.listeningLevelDbC + (10.0 * std::log10 (rms + 1e-30) - referenceDbfs);
        t.audibilityProfile[(size_t) b].push_back ({ hz * referencePower[g], hz, level });

        // The LFE alone, the same way
        double lfeSum = 0.0;

        for (size_t k = 0; k < n; ++k)
            if (std::abs (a.grid[k] - hz) <= 0.5 * erb)
                lfeSum += a.grid[k] * lfeGain2 * m.pLfe[k];

        const double lfeRms = (weight > 0.0 ? lfeSum / weight : 0.0) * erb * a.windowSeconds / 3.0;
        const double lfeLevel = tuning.listeningLevelDbC + (10.0 * std::log10 (lfeRms + 1e-30) - referenceDbfs);
        lfeHeardSum[b] += hz * lfeGain2 * m.pLfe[g] * audibleShare (hz, lfeLevel, tuning.thresholdSpreadDb);
        lfeHeardWeight[b] += hz * lfeGain2 * m.pLfe[g];
    }

    for (int b = 0; b < numBands; ++b)
        if (lfeHeardWeight[b] > 0.0)
            t.lfeHeard = std::max (t.lfeHeard, lfeHeardSum[b] / lfeHeardWeight[b]);

    if (! tuning.audibility)
        t.lfeHeard = weightTotal > 0.0 && lfeTotal / weightTotal > silencePower ? 1.0 : 0.0;

    // Share of listeners who hear a band at a given level; 1 when audibility is off
    const auto audible = [&] (int b, double splDb)
    {
        return t.audibleAt (b, splDb - t.bandSplDb[(size_t) b], tuning.thresholdSpreadDb, tuning.audibility);
    };

    for (int b = 0; b < numBands; ++b)
    {
        const double spl = splOf (b, reference[b]);
        const double phon = iso226Phon (bandCentreHz[b], spl);
        doubling[b] = loudnessDoublingDb (bandCentreHz[b], phon);
        t.bandSplDb[(size_t) b] = spl;
        t.bandPhon[(size_t) b] = phon;
        t.bandDoublingDb[(size_t) b] = doubling[b];
        t.bandAudible[(size_t) b] = t.audibleAt (b, 0.0, tuning.thresholdSpreadDb, tuning.audibility);
    }

    // What is heard of the reference: each band weighted by the share of
    // listeners who hear it, and how many hear the bass at all (its most
    // audible band). A system is then rated on the bass that is heard.
    double heardReference[numBands] = {}, heardTotal = 0.0, heardAtAll = 0.0;

    for (int b = 0; b < numBands; ++b)
    {
        heardReference[b] = reference[b] * t.bandAudible[(size_t) b];
        heardTotal += heardReference[b];
        heardAtAll = std::max (heardAtAll, t.bandAudible[(size_t) b]);
    }

    // For the verdict's gates: how many hear the bass at all, and its level, all bands together
    {
        double power = 0.0;

        for (int b = 0; b < numBands; ++b)
            power += std::pow (10.0, t.bandSplDb[(size_t) b] / 10.0);

        t.bassHeard = heardAtAll;
        t.bassSplDb = 10.0 * std::log10 (power + 1e-30);
    }

    // The ear (Moore et al. 2016 / 2018, the model of ISO 532-3). Each scenario's bass as a set
    // of spectral components in the sound field (each grid point and the width it stands for),
    // heard through the model: what the reference sounds like, what each playback system and the
    // downmix sound like, followed in time as the ear follows them.
    struct Heard
    {
        double longTerm = 0.0;              // long-term loudness, sone
        double up = 1.0, down = 1.0;        // its factor with every component moved up / down by the expanded uncertainty
        MooreLoudness::Pattern shortTerm {};    // short-term specific loudness
    };

    const bool useMoore = tuning.moore;     // the ear; Zwicker and the bands only when it is switched off

    // The filters judged for what is heard: those centred in the bass analysed (48 to 120 Hz).
    // Above, the rest of the mix, which SubGUARD does not analyse, sets what is heard.
    int judgedFilters = 0;
    while (judgedFilters < MooreLoudness::numFilters && MooreLoudness::filterHz (judgedFilters) <= bandLimits[ChainResult::numBands])
        ++judgedFilters;
    std::vector<Heard> heardBy;             // [0] reference, [1 + k] system k
    std::vector<MooreLoudness::Component> referenceComponents, downmixComponents;
    double mooreUp = 0.0, mooreDown = 0.0;  // the tolerance, in doublings of the reference's loudness

    // A filter's share of listeners who hear it: its excitation against the model's threshold,
    // thresholds spread as for audibility (thresholdSpreadDb)
    const auto filterHeard = [&] (int i, double specific, double shiftDb)
    {
        if (! tuning.audibility)
            return specific > 0.0 ? 1.0 : 0.0;
        const double z = (MooreLoudness::excitationFor (i, specific) + shiftDb - MooreLoudness::thresholdDb (i)) / std::max (tuning.thresholdSpreadDb, 0.1);
        return 0.5 * std::erfc (-z / std::sqrt (2.0));
    };

    // The intensity in the sound field of a grid point's power (as the components below), and the
    // loudness of an excitation moved by the expanded uncertainty (that of the band a filter is centred
    // in, the 20-30 Hz one under 60 Hz)
    const double fieldScale = std::pow (10.0, (tuning.listeningLevelDbC - referenceDbfs) / 10.0) * a.windowSeconds / 3.0;
    const auto fieldIntensity = [&] (size_t g)
    {
        const double lo = g > 0 ? a.grid[g - 1] : a.grid[g], hi = g + 1 < n ? a.grid[g + 1] : a.grid[g];
        return 0.5 * (hi - lo) * fieldScale;
    };
    const double uLow = expandedUncertaintyDb (0, false), uHigh = expandedUncertaintyDb (1, false);
    const auto shiftedLoudness = [&] (const MooreLoudness::Pattern& e, double shift, int filters)
    {
        MooreLoudness::Pattern moved = e;
        for (int i = 0; i < filters; ++i)
            moved[(size_t) i] += shift * (MooreLoudness::filterHz (i) < 60.0 ? uLow : uHigh);
        return MooreLoudness::dioticLoudness (MooreLoudness::specificLoudness (moved, filters));
    };

    if (useMoore)
    {
        t.moore = true;
        const double windowFactor = a.windowSeconds / 3.0;      // Hann window, as splOf

        const auto components = [&] (const auto& powerAt, double shiftAbs, double shiftRel)
        {
            std::vector<MooreLoudness::Component> c;

            for (size_t g = 0; g < n; ++g)
            {
                const int b = bandOf (a.grid[g]);
                const double p = powerAt (g);

                if (b < 0 || p <= 0.0)
                    continue;

                const double lo = g > 0 ? a.grid[g - 1] : a.grid[g], hi = g + 1 < n ? a.grid[g + 1] : a.grid[g];
                const double width = 0.5 * (hi - lo);
                const double level = tuning.listeningLevelDbC + 10.0 * std::log10 (p * width * windowFactor + 1e-30) - referenceDbfs;
                c.push_back ({ a.grid[g], level + shiftAbs * expandedUncertaintyDb (b, true) + shiftRel * expandedUncertaintyDb (b, false) });
            }

            return c;
        };

        // Each scenario's excitation is worked out once; a shift of every component by the same dB
        // (the tolerance, the uncertainty) is taken as the same shift of the excitation (the slight
        // change of the filters' lower slopes with level is left out). The uncertainty of a filter:
        // that of the band it is centred in, the 20-30 Hz one under 60 Hz (the lowest filter, 48 Hz,
        // hears the 20-30 Hz band through its lower skirt).
        const auto excite = [] (const std::vector<MooreLoudness::Component>& c)
        {
            return MooreLoudness::excitationOf (c, true, MooreLoudness::bassHighestFilterHz);
        };
        const auto loudnessShifted = [&] (const MooreLoudness::Pattern& e, double shift, bool relative)
        {
            MooreLoudness::Pattern moved = e;
            if (shift != 0.0)
                for (int i = 0; i < MooreLoudness::numFilters; ++i)
                {
                    const double fc = MooreLoudness::filterHz (i);
                    const int b = fc < 60.0 ? 0 : 1;
                    const double u = relative ? expandedUncertaintyDb (b, false) : 1.0;
                    moved[(size_t) i] += shift * u;
                }
            return MooreLoudness::dioticLoudness (MooreLoudness::specificLoudness (moved));
        };

        if (ears.size() != t.chains.size() + 1)
            ears.assign (t.chains.size() + 1, {});
        if (levelEars.size() != t.chains.size() * levelEarsPerChain)
            levelEars.assign (t.chains.size() * levelEarsPerChain, {});

        heardBy.resize (t.chains.size() + 1);
        const auto referenceAt = [&] (size_t g) { return referencePower[g]; };

        {
            const auto c = components (referenceAt, 0.0, 0.0);
            referenceComponents = c;


            const auto excitation = excite (c);
            const auto pattern = MooreLoudness::specificLoudness (excitation);
            const double now = MooreLoudness::dioticLoudness (pattern);
            auto& h = heardBy[0];
            h.longTerm = ears[0].step (pattern, earStep);
            h.shortTerm = ears[0].shortTerm;
            t.referenceSone = h.longTerm;

            // The tolerance, as the model hears it: the whole reference moved by it
            const double louder = loudnessShifted (excitation, tolerance, false);
            const double quieter = loudnessShifted (excitation, -tolerance, false);
            mooreUp = std::log2 ((louder + 1e-12) / (now + 1e-12));
            mooreDown = std::log2 ((now + 1e-12) / (quieter + 1e-12));
        }

        for (size_t k = 0; k < t.chains.size(); ++k)
        {
            const auto& chain = t.chains[k];
            const bool stereo = chain.kind == ChainResult::Kind::stereo;
            const auto powerAt = [&] (size_t g)
            {
                if (stereo)
                    return m.pF[g];
                const auto gain = gainsFor (chain, a.grid[g], lfeGain);
                return std::max (0.0, std::norm (gain.screen) * m.pF[g] + std::norm (gain.lfe) * m.pLfe[g]
                                        + 2.0 * (gain.screen * std::conj (gain.lfe) * cFL[g]).real());
            };

            const auto c = components (powerAt, 0.0, 0.0);
            if (stereo)
                downmixComponents = c;
            const auto excitation = excite (c);
            const auto pattern = MooreLoudness::specificLoudness (excitation);
            const double now = MooreLoudness::dioticLoudness (pattern);
            auto& h = heardBy[k + 1];
            h.longTerm = ears[k + 1].step (pattern, earStep);
            h.shortTerm = ears[k + 1].shortTerm;

            h.up = (loudnessShifted (excitation, 1.0, true) + 1e-12) / (now + 1e-12);
            h.down = (loudnessShifted (excitation, -1.0, true) + 1e-12) / (now + 1e-12);
        }

        // The verdict's gate: the share of listeners who hear the reference's bass in its most heard filter
        double most = 0.0;
        for (int i = 0; i < judgedFilters; ++i)
            most = std::max (most, filterHeard (i, heardBy[0].shortTerm[(size_t) i], 0.0));
        t.bassHeard = most;
    }

    // Zwicker model (ISO 532-1): the reference bass in third-octave bands, its loudness, and how
    // much a change of the tolerance (in dB, the whole bass up or down) moves that loudness
    t.zwicker = tuning.zwicker && ! useMoore;
    double referenceThirds[numBassThirds] = {}, thirdWeight[numBassThirds] = {};
    double toleranceUp = 0.0, toleranceDown = 0.0;

    const auto thirdLevels = [&] (const double* powers, double shiftDb)
    {
        return bassThirdLevels (powers, thirdWeight, a.windowSeconds, tuning.listeningLevelDbC, shiftDb);
    };

    if (t.zwicker)
    {
        for (size_t g = 0; g < n; ++g)
        {
            const int k = thirdOf (a.grid[g]);

            if (k >= 0 && bandOf (a.grid[g]) >= 0)
            {
                referenceThirds[k] += a.grid[g] * referencePower[g];
                thirdWeight[k] += a.grid[g];
            }
        }

        t.referenceSone = Loudness532::loudness (thirdLevels (referenceThirds, 0.0), true);
        const double up = Loudness532::loudness (thirdLevels (referenceThirds, tolerance), true);
        const double down = Loudness532::loudness (thirdLevels (referenceThirds, -tolerance), true);
        toleranceUp = std::log2 ((up + 1e-9) / (t.referenceSone + 1e-9));
        toleranceDown = std::log2 ((t.referenceSone + 1e-9) / (down + 1e-9));
    }

    // Each system against the reference, band by band
    double worst = -1.0;
    double levelSum = 0.0, levelMax = 0.0, levelWorst = 0.0, levelScoredDb = 0.0, levelLowest = 100.0;
    double worstUpper = 0.0, worstLower = 0.0, dependenceUpper = 0.0, dependenceLower = 0.0, levelUpper = 0.0, levelLower = 0.0;

    for (size_t k = 0; k < t.chains.size(); ++k)
    {
        auto& chain = t.chains[k];
        const bool isStereo = chain.kind == ChainResult::Kind::stereo;
        double band[numBands] = {}, total = 0.0;

        // For the level dependence: the same bands with the subwoofer off
        // its level, as they are and as an unrelated LFE would give them
        double screenPart[numBands] = {}, lfePart[numBands] = {}, crossPart[numBands] = {};
        double thirds[numBassThirds] = {};

        for (size_t g = 0; g < n; ++g)
        {
            const double hz = a.grid[g];
            const int b = bandOf (hz);

            if (b < 0)
                continue;

            double power;

            if (isStereo)
            {
                // The mix with its LFE left out, as every two-channel downmix does.
                // Only the LFE is taken away: the screen channels are summed as
                // in the reference, so that how L, C and R fold together (which
                // is not the LFE's doing) does not count as a loss.
                power = m.pF[g];
            }
            else
            {
                const auto gain = gainsFor (chain, hz, lfeGain);
                const double screen = std::norm (gain.screen) * m.pF[g], lfe = std::norm (gain.lfe) * m.pLfe[g];
                const double cross = 2.0 * (gain.screen * std::conj (gain.lfe) * cFL[g]).real();
                power = screen + lfe + cross;
                screenPart[b] += hz * screen;
                lfePart[b] += hz * lfe;
                crossPart[b] += hz * cross;
            }

            band[b] += hz * std::max (power, 0.0);
            total += hz * std::max (power, 0.0);

            if (const int k = thirdOf (hz); k >= 0)
                thirds[k] += hz * std::max (power, 0.0);
        }

        chain.changeDb = limited ((total + 1e-60) / (referenceTotal + 1e-60));
        chain.penalty = 0.0;
        double chainScore = 100.0;     // the worst band heard (see bandScore)
        double chainUpper = 100.0, chainLower = 100.0;     // the same, read with U toward and against conformity (ISO 14253-1)
        bool anyBand = false;

        for (int b = 0; b < numBands; ++b)
        {
            if (reference[b] <= 0.0 && band[b] <= 0.0)
                continue;

            chain.bandChangeDb[(size_t) b] = limited ((band[b] + 1e-60) / (reference[b] + 1e-60));

            // The band that moves most down and most up (bands with no reference bass left out)
            if (reference[b] > 1e-6 * referenceTotal)
            {
                const bool first = ! anyBand;
                anyBand = true;
                chain.minChangeDb = first ? chain.bandChangeDb[(size_t) b] : std::min (chain.minChangeDb, chain.bandChangeDb[(size_t) b]);
                chain.maxChangeDb = first ? chain.bandChangeDb[(size_t) b] : std::max (chain.maxChangeDb, chain.bandChangeDb[(size_t) b]);
            }

            // A band counts when the median listener hears it, in the reference or on this system
            // (inaudible bass made audible by a boost) (ISO 226:2023, ISO 28961)
            const bool counted = t.bandAudible[(size_t) b] >= Verdict::heardGate || audible (b, splOf (b, band[b])) >= Verdict::heardGate;
            // The stereo downmix without LFE, band model only (the ear switched off, a study mode):
            // judged on detectability. What is heard in multichannel should stay detectable in the
            // downmix (Free TV Australia OP-60, 4). With the ear (the default), the downmix is judged
            // by the ST 202 tolerance as the systems are, below, and these ratings are replaced.
            if (isStereo)
            {
                const double heardBefore = t.bandAudible[(size_t) b];
                // The real change, not the display limit of +/- 24 dB: a band with nothing left is gone
                const double realChangeDb = 10.0 * std::log10 (std::max (band[b], 1e-300) / std::max (reference[b], 1e-300));
                const double heardAfter = t.audibleAt (b, realChangeDb, tuning.thresholdSpreadDb, tuning.audibility);
                const bool lost = heardBefore >= Verdict::heardGate && heardAfter < Verdict::heardGate;

                // A band that stays heard scores 100; a lost one 50 when the median listener just
                // stops hearing it, down to 0 when nobody hears it any more
                const double score = lost ? 50.0 * std::clamp (heardAfter / Verdict::heardGate, 0.0, 1.0) : 100.0;
                chain.bandRated[(size_t) b] = (100.0 - score) / 100.0;
                chainScore = std::min (chainScore, score);

                // Each level (before, after) moved by its expanded uncertainty, toward conformity
                // (heard less before, more after) and away from it
                const double u = expandedUncertaintyDb (b, true);
                const auto rate = [&] (double shift)
                {
                    const double before = t.audibleAt (b, -shift, tuning.thresholdSpreadDb, tuning.audibility);
                    const double after = t.audibleAt (b, realChangeDb + shift, tuning.thresholdSpreadDb, tuning.audibility);
                    return before >= Verdict::heardGate && after < Verdict::heardGate
                             ? 50.0 * std::clamp (after / Verdict::heardGate, 0.0, 1.0) : 100.0;
                };
                chainUpper = std::min (chainUpper, rate (u));
                chainLower = std::min (chainLower, rate (-u));
                continue;
            }

            const double score = counted ? bandScore (chain.bandChangeDb[(size_t) b], tolerance, doubling[b]) : 100.0;
            chain.bandRated[(size_t) b] = (100.0 - score) / 100.0;
            chainScore = std::min (chainScore, score);

            if (counted)
            {
                const double size = std::abs (chain.bandChangeDb[(size_t) b]), u = expandedUncertaintyDb (b, false);
                chainUpper = std::min (chainUpper, bandScore (std::max (size - u, 0.0), tolerance, doubling[b]));
                chainLower = std::min (chainLower, bandScore (size + u, tolerance, doubling[b]));
            }
        }

        chain.penalty = (100.0 - chainScore) / 100.0;
        chain.penaltyUpper = (100.0 - chainUpper) / 100.0;     // the smallest penalty the reading allows
        chain.penaltyLower = (100.0 - chainLower) / 100.0;     // the largest

        // Zwicker model: the playback systems are rated on the loudness of the whole bass (the
        // stereo downmix keeps its band-by-band rating: its infra-bass weight is per band)
        if (t.zwicker && ! isStereo)
            chain.penalty = heardAtAll >= Verdict::heardGate
                              ? (100.0 - zwickerScore (Loudness532::loudness (thirdLevels (thirds, 0.0), true), t.referenceSone,
                                                       toleranceUp, toleranceDown, chain.loudnessRatio)) / 100.0
                              : 0.0;

        if (t.zwicker && ! isStereo)
            chain.penaltyUpper = chain.penaltyLower = chain.penalty;    // one loudness for the whole bass: no band reading to move

        // The ear (Moore): what the listener hears on this system against the reference
        if (useMoore)
        {
            const auto& h = heardBy[k + 1];
            const auto& ref = heardBy[0];

            // Every system, the downmix without LFE included (the user's choice: the ST 202 tolerance
            // also judges what the downmix loses; the standard itself is written for the cinema)
            {
                // The ST 202 tolerance, as the model hears it (the reference moved by it), the score
                // as for the bands: 50 at the tolerance, 0 a doubling of loudness past it
                double systemHeard = 0.0;
                for (int i = 0; i < judgedFilters; ++i)
                    systemHeard = std::max (systemHeard, filterHeard (i, h.shortTerm[(size_t) i], 0.0));
                const bool counts = t.bassHeard >= Verdict::heardGate || systemHeard >= Verdict::heardGate;
                double ratio = 1.0;
                const double score = counts ? zwickerScore (h.longTerm, ref.longTerm, mooreUp, mooreDown, ratio) : 100.0;
                double dummy = 1.0;
                const double withUp = counts ? zwickerScore (h.longTerm * h.up, ref.longTerm, mooreUp, mooreDown, dummy) : 100.0;
                const double withDown = counts ? zwickerScore (h.longTerm * h.down, ref.longTerm, mooreUp, mooreDown, dummy) : 100.0;
                const bool crosses = (h.longTerm * h.up - ref.longTerm) * (h.longTerm * h.down - ref.longTerm) <= 0.0;
                chain.loudnessRatio = ratio;
                // In dB as the tolerance scale reads it: a loudness change worth the tolerance reads T dB
                {
                    const double doublings = std::log2 (std::max (ratio, 1e-12));
                    const double per = doublings >= 0.0 ? mooreUp : mooreDown;
                    chain.heardChangeDb = per > 1e-9 ? std::clamp (tolerance * doublings / per, -changeLimitDb, changeLimitDb) : 0.0;
                }
                chain.penalty = (100.0 - score) / 100.0;
                chain.penaltyUpper = counts ? (100.0 - (crosses ? 100.0 : std::max (withUp, withDown))) / 100.0 : 0.0;
                chain.penaltyLower = (100.0 - std::min (withUp, withDown)) / 100.0;

                // For the report, band by band: the downmix's bands against the tolerance (display)
                if (isStereo)
                    for (int b = 0; b < numBands; ++b)
                        chain.bandRated[(size_t) b] = t.bandAudible[(size_t) b] >= Verdict::heardGate
                                                          ? (100.0 - bandScore (chain.bandChangeDb[(size_t) b], tolerance, doubling[b])) / 100.0 : 0.0;
            }
        }

        if (isStereo)
        {
            t.downmixChangeDb = useMoore ? chain.heardChangeDb : chain.changeDb;
            t.dependence = tuning.dependenceCeiling * chain.penalty;
            dependenceUpper = tuning.dependenceCeiling * chain.penaltyUpper;
            dependenceLower = tuning.dependenceCeiling * chain.penaltyLower;
            continue;
        }

        worstUpper = std::max (worstUpper, chain.weight * chain.penaltyUpper);
        worstLower = std::max (worstLower, chain.weight * chain.penaltyLower);

        // The worst system; between equals (several at 0), the one that moves the bass most
        if (chain.weight * chain.penalty > worst + 1e-9
            || (chain.weight * chain.penalty > worst - 1e-9 && t.worstChain >= 0
                && std::max (std::abs (chain.minChangeDb), std::abs (chain.maxChangeDb))
                     > std::max (std::abs (t.chains[(size_t) t.worstChain].minChangeDb), std::abs (t.chains[(size_t) t.worstChain].maxChangeDb))))
        {
            worst = std::max (worst, chain.weight * chain.penalty);
            t.worstChain = (int) k;
        }

        // Level dependence of this system, with the ear (Moore): for each subwoofer level (1 to 3 dB
        // off, within the subwoofer channel's tolerance, SMPTE ST 202 6.3), what the listener hears
        // change against what an unrelated LFE would give. R = [N(system, sub off) / N(system)] /
        // [N(unrelated, sub off) / N(unrelated)], each a long-term loudness; rated as a playback
        // system (the ST 202 tolerance as the ear hears it); the worst case over systems and levels.
        if (useMoore)
        {
            std::vector<double> screenI, lfeI, crossI;
            std::vector<MooreLoudness::Component> shapes;
            double lfeSum = 0.0;

            for (size_t g = 0; g < n; ++g)
            {
                const double hz = a.grid[g];
                if (bandOf (hz) < 0)
                    continue;

                const auto gain = gainsFor (chain, hz, lfeGain);
                const double f = fieldIntensity (g);
                const double s = f * std::norm (gain.screen) * m.pF[g], l = f * std::norm (gain.lfe) * m.pLfe[g];
                const double x = f * 2.0 * (gain.screen * std::conj (gain.lfe) * cFL[g]).real();
                screenI.push_back (s);
                lfeI.push_back (l);
                crossI.push_back (x);
                lfeSum += l;
                shapes.push_back ({ hz, 10.0 * std::log10 (std::max (s + l + x, 1e-30)) });
            }

            if (lfeSum > 0.0)
            {
                const auto map = MooreLoudness::excitationMap (shapes, true, MooreLoudness::bassHighestFilterHz);
                const size_t base = k * levelEarsPerChain;
                std::vector<double> now (screenI.size());

                // The long-term loudness of intensities on ear `ear`; up and down: the ratio a shift of
                // the excitation by the expanded uncertainty gives (as for the systems); heard: the share of
                // listeners who hear it in its most heard filter
                const auto listen = [&] (size_t ear, double* up, double* down, double* heard)
                {
                    const auto e = MooreLoudness::excitationFrom (map, now);
                    const auto pattern = MooreLoudness::specificLoudness (e, map.filters);
                    const double instant = MooreLoudness::dioticLoudness (pattern);
                    auto& ar = levelEars[ear];
                    const double longTerm = ar.step (pattern, earStep);

                    if (up != nullptr)
                    {
                        *up = (shiftedLoudness (e, 1.0, map.filters) + 1e-12) / (instant + 1e-12);
                        *down = (shiftedLoudness (e, -1.0, map.filters) + 1e-12) / (instant + 1e-12);
                        *heard = 0.0;
                        for (int i = 0; i < judgedFilters; ++i)
                            *heard = std::max (*heard, filterHeard (i, ar.shortTerm[(size_t) i], 0.0));
                    }

                    return longTerm;
                };

                for (size_t j = 0; j < now.size(); ++j)
                    now[j] = screenI[j] + lfeI[j];
                const double unrelatedNow = listen (base, nullptr, nullptr, nullptr);

                for (size_t j = 0; j < now.size(); ++j)
                    now[j] = screenI[j] + lfeI[j] + crossI[j];
                const double systemNow = listen (base + 1, nullptr, nullptr, nullptr);

                for (int v = 0; v < numLevelSteps; ++v)
                {
                    const double gain = std::pow (10.0, levelSteps[v] / 20.0);
                    double up = 1.0, down = 1.0, heard = 0.0;

                    for (size_t j = 0; j < now.size(); ++j)
                        now[j] = screenI[j] + gain * gain * lfeI[j] + gain * crossI[j];
                    const double moved = listen (base + 2 + 2 * (size_t) v, &up, &down, &heard);

                    for (size_t j = 0; j < now.size(); ++j)
                        now[j] = screenI[j] + gain * gain * lfeI[j];
                    const double expected = listen (base + 3 + 2 * (size_t) v, nullptr, nullptr, nullptr);

                    const double r = ((moved + 1e-12) / (systemNow + 1e-12)) / ((expected + 1e-12) / (unrelatedNow + 1e-12));
                    const bool counts = t.bassHeard >= Verdict::heardGate || heard >= Verdict::heardGate;
                    double ratio = 1.0, dummy = 1.0;
                    const double score = counts ? zwickerScore (r, 1.0, mooreUp, mooreDown, ratio) : 100.0;
                    const double withUp = counts ? zwickerScore (r * up, 1.0, mooreUp, mooreDown, dummy) : 100.0;
                    const double withDown = counts ? zwickerScore (r * down, 1.0, mooreUp, mooreDown, dummy) : 100.0;
                    const bool crosses = (r * up - 1.0) * (r * down - 1.0) <= 0.0;
                    const double scoreUpper = counts ? (crosses ? 100.0 : std::max (withUp, withDown)) : 100.0;
                    const double scoreLower = std::min (withUp, withDown);

                    // In dB as the tolerance scale reads it
                    const double doublings = std::log2 (std::max (r, 1e-12));
                    const double per = doublings >= 0.0 ? mooreUp : mooreDown;
                    const double heardDb = counts && per > 1e-9 ? std::clamp (tolerance * doublings / per, -changeLimitDb, changeLimitDb) : 0.0;

                    if (score < levelLowest)
                    {
                        levelLowest = score;
                        levelScoredDb = heardDb;
                    }

                    levelWorst = std::max (levelWorst, chain.weight * (100.0 - score) / 100.0);
                    levelUpper = std::max (levelUpper, chain.weight * (100.0 - scoreUpper) / 100.0);
                    levelLower = std::max (levelLower, chain.weight * (100.0 - scoreLower) / 100.0);
                    levelSum += std::abs (heardDb);
                    ++t.levelScenarios;

                    if (std::abs (heardDb) > std::abs (levelMax))
                        levelMax = heardDb;
                }
            }
        }
        else
        // Level dependence of this system, band model (the ear switched off): for each subwoofer
        // level, the difference from what an unrelated LFE would give, band by band, rated as a
        // playback system is; the worst case over systems and levels
        for (int v = 0; v < numLevelSteps; ++v)
        {
            const double gain = std::pow (10.0, levelSteps[v] / 20.0);
            double worstBand = 0.0, score = 100.0, scoreUpper = 100.0, scoreLower = 100.0;

            for (int b = 0; b < numBands; ++b)
            {
                const double unrelated = screenPart[b] + lfePart[b];

                if (lfePart[b] <= 0.0 || reference[b] <= 1e-6 * referenceTotal)
                    continue;

                const double now = std::max (unrelated + crossPart[b], 0.0);
                const double moved = std::max (screenPart[b] + gain * gain * lfePart[b] + gain * crossPart[b], 0.0);
                const double heard = audible (b, splOf (b, std::max (now, moved)));
                const double expected = limited ((screenPart[b] + gain * gain * lfePart[b] + 1e-60) / (unrelated + 1e-60));
                const double actual = limited ((moved + 1e-60) / (now + 1e-60));
                const double difference = actual - expected;

                if (t.bandAudible[(size_t) b] >= Verdict::heardGate || heard >= Verdict::heardGate)
                {
                    const double s = bandScore (difference, tolerance, doubling[b]);
                    score = std::min (score, s);

                    // The difference behind the lowest score, for the reasons shown
                    if (s < levelLowest)
                    {
                        levelLowest = s;
                        levelScoredDb = difference;
                    }
                    const double u = expandedUncertaintyDb (b, false);
                    scoreUpper = std::min (scoreUpper, bandScore (std::max (std::abs (difference) - u, 0.0), tolerance, doubling[b]));
                    scoreLower = std::min (scoreLower, bandScore (std::abs (difference) + u, tolerance, doubling[b]));
                }

                if (heard * std::abs (difference) > std::abs (worstBand))
                    worstBand = heard * difference;
            }

            levelWorst = std::max (levelWorst, chain.weight * (100.0 - score) / 100.0);
            levelUpper = std::max (levelUpper, chain.weight * (100.0 - scoreUpper) / 100.0);
            levelLower = std::max (levelLower, chain.weight * (100.0 - scoreLower) / 100.0);
            levelSum += std::abs (worstBand);
            ++t.levelScenarios;

            if (std::abs (worstBand) > std::abs (levelMax))
                levelMax = worstBand;
        }
    }

    // Shown: the mean difference over every system and subwoofer level, and the largest.
    // Rated: the worst system and level, as for the interaction.
    t.levelMeanDb = t.levelScenarios > 0 ? levelSum / t.levelScenarios : 0.0;
    t.levelDeviationDb = levelMax;
    t.levelScoredDb = levelScoredDb;
    t.levelDependence = std::clamp (levelWorst, 0.0, 1.0);

    // Two separate risks. Interaction: the worst that a playback system does
    // to the bass, since a mix is only as safe as its worst plausible outcome.
    // Dependence: how much of the bass exists only in the LFE.
    // The score is the worst case: 50 is the tolerance (SMPTE ST 202)
    t.interaction = std::clamp (worst, 0.0, 1.0);
    t.robustness = 100.0 * (1.0 - std::max ({ t.interaction, t.dependence, tuning.levelDependenceWeight * t.levelDependence }));
    t.robustnessUpper = 100.0 * (1.0 - std::max ({ std::clamp (worstUpper, 0.0, 1.0), dependenceUpper,
                                                   tuning.levelDependenceWeight * std::clamp (levelUpper, 0.0, 1.0) }));
    t.robustnessLower = 100.0 * (1.0 - std::max ({ std::clamp (worstLower, 0.0, 1.0), dependenceLower,
                                                   tuning.levelDependenceWeight * std::clamp (levelLower, 0.0, 1.0) }));

    computeOthers (a, t, level, lfeGain, reference, referenceTotal, doubling);

    // Overlap: RMS level of each group per band. A mean per-bin power over a
    // band of width W becomes an RMS power of mean . W . window / 3 (Hann window).
    for (size_t b = 0; b < 3; ++b)
    {
        const double lo = Translation::bandEdges[b], hi = Translation::bandEdges[b + 1];
        double screen = 0.0, lfe = 0.0, weight = 0.0;

        for (size_t g = 0; g < n; ++g)
            if (a.grid[g] >= lo && a.grid[g] < hi)
            {
                screen += a.grid[g] * m.pF[g];
                lfe += a.grid[g] * lfeGain2 * m.pLfe[g];
                weight += a.grid[g];
            }

        if (weight <= 0.0)
            continue;

        const double scale = (hi - lo) * a.windowSeconds / 3.0 / weight;
        auto& o = t.overlap[b];
        o.screenDb = 10.0 * std::log10 (screen * scale + 1e-30);
        o.lfeDb = 10.0 * std::log10 (lfe * scale + 1e-30);

        if (screen * scale > 1e-18 && lfe * scale > 1e-18)
            o.amount = std::clamp (1.0 - std::abs (o.screenDb - o.lfeDb) / overlapWindowDb, 0.0, 1.0);
    }

    // Nothing in the LFE: the LFE alone is not heard by the median listener and, in whatever phase,
    // it cannot move the screen's bass heard by more than the expanded uncertainty of the
    // measurement. There is then no LFE / screen relation to judge: 100, "no LFE" (the readings
    // above stay for display). With the ear (Moore) by default; band by band (ISO 226:2023,
    // ISO 28961, at most 20 log10 (1 + r) dB for an amplitude ratio r) when it is switched off.
    bool lfeCounts = false;

    // With the ear (Moore): the LFE alone heard in its most heard filter, or able, in whatever phase
    // (each point's amplitudes added or opposed), to move the loudness of the screen's bass beyond what
    // a shift of the excitation by the expanded uncertainty gives
    if (useMoore && tuning.audibility)
    {
        std::vector<MooreLoudness::Component> lfeAlone, screenAlone;
        std::vector<double> most, least, screenI;

        for (size_t g = 0; g < n; ++g)
        {
            if (bandOf (a.grid[g]) < 0)
                continue;

            const double f = fieldIntensity (g), sc = f * m.pF[g], lf = f * lfeGain2 * m.pLfe[g];
            if (lf > 0.0)
                lfeAlone.push_back ({ a.grid[g], 10.0 * std::log10 (lf) });
            screenAlone.push_back ({ a.grid[g], 10.0 * std::log10 (std::max (sc, 1e-30)) });
            screenI.push_back (sc);
            most.push_back (std::pow (std::sqrt (sc) + std::sqrt (lf), 2.0));
            least.push_back (std::pow (std::sqrt (sc) - std::sqrt (lf), 2.0));
        }

        const auto heardIn = [&] (const MooreLoudness::Pattern& e)
        {
            double heard = 0.0;
            const auto pattern = MooreLoudness::specificLoudness (e);
            for (int i = 0; i < judgedFilters; ++i)
                heard = std::max (heard, filterHeard (i, pattern[(size_t) i], 0.0));
            return heard;
        };

        if (! lfeAlone.empty() && heardIn (MooreLoudness::excitationOf (lfeAlone, true, MooreLoudness::bassHighestFilterHz)) >= Verdict::heardGate)
            lfeCounts = true;
        else if (! lfeAlone.empty())
        {
            const auto map = MooreLoudness::excitationMap (screenAlone, true, MooreLoudness::bassHighestFilterHz);
            const auto screenE = MooreLoudness::excitationFrom (map, screenI);
            const auto loudness = [&] (const MooreLoudness::Pattern& e) { return MooreLoudness::dioticLoudness (MooreLoudness::specificLoudness (e, map.filters)); };
            const double screenN = loudness (screenE);
            const double up = (shiftedLoudness (screenE, 1.0, map.filters) + 1e-12) / (screenN + 1e-12);
            const double down = (shiftedLoudness (screenE, -1.0, map.filters) + 1e-12) / (screenN + 1e-12);
            const double louder = (loudness (MooreLoudness::excitationFrom (map, most)) + 1e-12) / (screenN + 1e-12);
            const double quieter = (loudness (MooreLoudness::excitationFrom (map, least)) + 1e-12) / (screenN + 1e-12);
            // The bass heard: the screen alone, the screen with the LFE in phase, or the reference
            const double bassHeard = std::max ({ heardIn (screenE), heardIn (MooreLoudness::excitationFrom (map, most)), t.bassHeard });
            lfeCounts = bassHeard >= Verdict::heardGate && (louder > up || quieter < down);
        }
    }
    else
    for (int b = 0; b < numBands && ! lfeCounts; ++b)
    {
        if (lfeBand[b] <= 0.0)
            continue;

        const double heardAlone = lfeHeardWeight[b] > 0.0 ? lfeHeardSum[b] / lfeHeardWeight[b] : 0.0;
        const double ratio = std::sqrt (lfeBand[b] / std::max (screenBand[b], 1e-300));
        const double mostDb = 20.0 * std::log10 (1.0 + ratio);
        const bool bandHeard = t.bandAudible[(size_t) b] >= Verdict::heardGate;
        lfeCounts = (tuning.audibility ? heardAlone >= Verdict::heardGate : lfeBand[b] / std::max (bandWeight[b], 1e-300) > silencePower)
                    || (bandHeard && mostDb >= expandedUncertaintyDb (b, false));
    }

    if (! lfeCounts)
    {
        t.noLfe = true;
        t.hasBass = false;
        t.robustness = t.robustnessUpper = t.robustnessLower = 100.0;
        t.interaction = t.dependence = t.levelDependence = 0.0;
    }

    return t;
}

} // namespace subguard
