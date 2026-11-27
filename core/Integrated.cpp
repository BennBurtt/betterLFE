#include "Integrated.h"

#include <cmath>

namespace subguard
{

namespace
{
    template <typename T>
    void accumulate (std::vector<T>& into, const std::vector<T>& from, double w)
    {
        if (into.size() != from.size())
            into.assign (from.size(), T {});

        for (size_t i = 0; i < from.size(); ++i)
            into[i] += from[i] * w;
    }

    void accumulateMatrix (Analysis::Matrix& into, const Analysis::Matrix& from, double w)
    {
        accumulate (into.pF, from.pF, w);
        accumulate (into.pLfe, from.pLfe, w);
        accumulate (into.pL, from.pL, w);
        accumulate (into.pC, from.pC, w);
        accumulate (into.pR, from.pR, w);
        accumulate (into.reLC, from.reLC, w);
        accumulate (into.reRC, from.reRC, w);
        accumulate (into.cFLfe, from.cFLfe, w);
        accumulate (into.cLC, from.cLC, w);
        accumulate (into.cLR, from.cLR, w);
        accumulate (into.cCR, from.cCR, w);
        accumulate (into.cLLfe, from.cLLfe, w);
        accumulate (into.cCLfe, from.cCLfe, w);
        accumulate (into.cRLfe, from.cRLfe, w);
        accumulate (into.sigma, from.sigma, w);
        accumulate (into.sigmaScreen, from.sigmaScreen, w);
    }
}

void IntegratedBass::add (const Analysis& a, const Translation& t, double blockSeconds)
{
    // Absolute gate
    if (! t.hasBass || t.bassHeard < heardGate || a.matrix.pF.size() != a.grid.size())
        return;

    if (grid.empty())
    {
        grid = a.grid;
        windowSeconds = a.windowSeconds;
    }

    auto& bin = bins[(int) std::floor (t.bassSplDb / binDb)];
    bin.seconds += blockSeconds;
    bin.power += blockSeconds * std::pow (10.0, t.bassSplDb / 10.0);
    accumulateMatrix (bin.sum, a.matrix, blockSeconds);
}

void IntegratedBass::merge (const IntegratedBass& other)
{
    if (grid.empty())
    {
        grid = other.grid;
        windowSeconds = other.windowSeconds;
    }

    for (const auto& [key, from] : other.bins)
    {
        auto& bin = bins[key];
        bin.seconds += from.seconds;
        bin.power += from.power;
        accumulateMatrix (bin.sum, from.sum, 1.0);
    }
}

bool IntegratedBass::integrated (Analysis& out, double& gateDb, double& seconds) const
{
    double allSeconds = 0.0, allPower = 0.0;

    for (const auto& [key, bin] : bins)
    {
        allSeconds += bin.seconds;
        allPower += bin.power;
    }

    seconds = 0.0;
    gateDb = -300.0;

    if (allSeconds <= 0.0)
        return false;

    // Relative gate: 10 dB under the power mean of the blocks the absolute gate kept
    gateDb = 10.0 * std::log10 (allPower / allSeconds) + relativeGateDb;
    Analysis::Matrix sum;

    for (const auto& [key, bin] : bins)
    {
        if ((double) (key + 1) * binDb <= gateDb)      // the whole bin under the gate
            continue;

        seconds += bin.seconds;
        accumulateMatrix (sum, bin.sum, 1.0);
    }

    if (seconds <= 0.0)
        return false;

    out = Analysis();
    out.grid = grid;
    out.windowSeconds = windowSeconds;
    accumulateMatrix (out.matrix, sum, 1.0 / seconds);
    return true;
}

} // namespace subguard
