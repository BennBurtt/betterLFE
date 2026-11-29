#include "ChannelGuess.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace subguard
{

ChannelGuess::ChannelGuess (int numChannels, double sampleRate)
    : n (std::max (numChannels, 0)), rate (sampleRate),
      lowState ((size_t) n * 4, 0.0), energy ((size_t) n, 0.0), lowEnergy ((size_t) n, 0.0), cross ((size_t) n * (size_t) n, 0.0)
{
}

void ChannelGuess::add (const float* x, int numFrames)
{
    // Fourth-order low-pass near 120 Hz (four one-pole stages): what is left is the bass
    const double a = 1.0 - std::exp (-2.0 * 3.14159265358979 * 120.0 * 1.6 / rate);

    for (int i = 0; i < numFrames; ++i, x += n)
    {
        for (int c = 0; c < n; ++c)
        {
            const double v = x[c];
            double* s = &lowState[(size_t) c * 4];
            s[0] += a * (v - s[0]); s[1] += a * (s[0] - s[1]); s[2] += a * (s[1] - s[2]); s[3] += a * (s[2] - s[3]);
            energy[(size_t) c] += v * v;
            lowEnergy[(size_t) c] += s[3] * s[3];

            for (int d = c + 1; d < n; ++d)
                cross[(size_t) c * (size_t) n + (size_t) d] += v * x[d];
        }
        ++frames;
    }
}

ChannelGuess::Result ChannelGuess::result (bool french) const
{
    Result r;
    r.channels.resize ((size_t) n);

    for (int c = 0; c < n; ++c)
    {
        auto& ch = r.channels[(size_t) c];
        ch.rmsDb = frames > 0 ? 10.0 * std::log10 (energy[(size_t) c] / (double) frames + 1e-30) : -300.0;
        ch.lowShare = energy[(size_t) c] > 0.0 ? std::min (1.0, lowEnergy[(size_t) c] / energy[(size_t) c]) : 0.0;
    }

    const auto corr = [&] (int i, int j)
    {
        if (i > j) std::swap (i, j);
        const double d = std::sqrt (energy[(size_t) i] * energy[(size_t) j]);
        return d > 0.0 ? cross[(size_t) i * (size_t) n + (size_t) j] / d : 0.0;
    };

    if (n < 4)
        return r;

    // The LFE: the channel with the most of its energy under 120 Hz (and some signal)
    int lfe = -1;
    double best = -1.0, second = -1.0;
    for (int c = 0; c < n; ++c)
        if (r.channels[(size_t) c].rmsDb > -90.0)
        {
            const double s = r.channels[(size_t) c].lowShare;
            if (s > best) { second = best; best = s; lfe = c; }
            else if (s > second) second = s;
        }

    // L and R: the most alike pair among the others, levels within 6 dB
    int left = -1, right = -1;
    double pair = -2.0, nextPair = -2.0;
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
        {
            if (i == lfe || j == lfe || std::abs (r.channels[(size_t) i].rmsDb - r.channels[(size_t) j].rmsDb) > 6.0)
                continue;
            const double c = corr (i, j);
            if (c > pair) { nextPair = pair; pair = c; left = i; right = j; }
            else if (c > nextPair) nextPair = c;
        }

    // C: of the rest, the most alike to L + R
    int centre = -1;
    double centreBest = -2.0, centreNext = -2.0;
    if (left >= 0)
        for (int c = 0; c < n; ++c)
        {
            if (c == lfe || c == left || c == right)
                continue;
            const double el = energy[(size_t) left], er = energy[(size_t) right], ec = energy[(size_t) c];
            const double num = (c < left ? cross[(size_t) c * (size_t) n + (size_t) left] : cross[(size_t) left * (size_t) n + (size_t) c])
                             + (c < right ? cross[(size_t) c * (size_t) n + (size_t) right] : cross[(size_t) right * (size_t) n + (size_t) c]);
            const double den = std::sqrt (ec * (el + er + 2.0 * cross[(size_t) left * (size_t) n + (size_t) right]));
            const double v = den > 0.0 ? num / den : 0.0;
            if (v > centreBest) { centreNext = centreBest; centreBest = v; centre = c; }
            else if (v > centreNext) centreNext = v;
        }

    r.proposal = { { left, centre, right, lfe } };
    r.lfeLowShare = best;
    r.pairCorrelation = pair;
    r.centreCorrelation = centreBest;
    r.confident = lfe >= 0 && best > 0.8 && best - second > 0.3 && left >= 0 && pair - nextPair > 0.1 && centre >= 0;

    char text[512];
    std::snprintf (text, sizeof (text),
                   french ? "LFE = voie %d (%.0f %% de son énergie sous 120 Hz ; la suivante : %.0f %%) ; L / R = voies %d et %d (corrélation %.2f ; la paire suivante : %.2f) ; C = voie %d (corrélation avec L + R %.2f)"
                          : "LFE = ch. %d (%.0f %% of its energy under 120 Hz; the next one: %.0f %%); L / R = ch. %d and %d (correlation %.2f; the next pair: %.2f); C = ch. %d (correlation with L + R %.2f)",
                   lfe + 1, 100.0 * best, 100.0 * std::max (second, 0.0), left + 1, right + 1, pair, std::max (nextPair, 0.0), centre + 1, centreBest);
    r.why = text;
    return r;
}

bool ChannelGuess::agrees (const Result& r, const std::array<int, 4>& d)
{
    // The LFE, and L / R as a pair (either way round: their order is a convention the content cannot tell)
    const bool pairSame = (d[0] == r.proposal[0] && d[2] == r.proposal[2]) || (d[0] == r.proposal[2] && d[2] == r.proposal[0]);
    return d[3] == r.proposal[3] && pairSame;
}

} // namespace subguard
