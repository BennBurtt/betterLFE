#include "Verdict.h"

#include <algorithm>
#include <cmath>

namespace subguard
{

Verdict::Verdict (double block)
    : blockSeconds (std::max (block, 1e-3)),
      window ((size_t) std::max (1L, std::lround (shortTermSeconds / blockSeconds))),
      recent (window, Block { false, 0.0, 0.0 })
{
}

void Verdict::add (double score, bool hasBass, double heard, double splDb)
{
    recent[next] = { hasBass && heard >= heardGate, score, std::pow (10.0, splDb / 10.0) };
    next = (next + 1) % window;
    filled = std::min (filled + 1, window);

    // Short-term value over the blocks so far in the window (the first ones too, once half a window is heard)
    size_t heardBlocks = 0;
    double scoreSum = 0.0, powerSum = 0.0;

    for (size_t i = 0; i < filled; ++i)
        if (recent[i].heard)
        {
            ++heardBlocks;
            scoreSum += recent[i].score;
            powerSum += recent[i].power;
        }

    if ((double) heardBlocks < minGatedShare * (double) window)
        return;

    values.push_back ({ scoreSum / (double) heardBlocks, 10.0 * std::log10 (powerSum / (double) heardBlocks + 1e-300) });
}

Verdict::Result Verdict::evaluate (const std::vector<ShortTerm>& values, double blockSeconds)
{
    Result r;

    if (values.empty())
        return r;

    // Relative gate: 20 dB under the power mean of the short-term levels
    double power = 0.0;

    for (const auto& v : values)
        power += std::pow (10.0, v.levelDb / 10.0);

    r.gateDb = 10.0 * std::log10 (power / (double) values.size() + 1e-300) + relativeGateDb;

    std::vector<double> scores;

    for (const auto& v : values)
        if (v.levelDb >= r.gateDb)
            scores.push_back (v.score);

    if (scores.empty())
        return r;

    std::sort (scores.begin(), scores.end());
    r.hasBass = true;
    r.score = scores[(size_t) std::floor (percentile * (double) (scores.size() - 1))];
    r.pass = r.score >= passScore;
    r.gatedSeconds = (double) scores.size() * blockSeconds;
    r.belowSeconds = (double) std::count_if (scores.begin(), scores.end(), [] (double s) { return s < passScore; }) * blockSeconds;
    return r;
}

} // namespace subguard
