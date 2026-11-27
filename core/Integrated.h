// Integrated measurement of the bass, for information: the cross-spectral
// matrix of L, C, R and the LFE every 0.1 s, kept when the median listener
// hears the bass (ISO 226:2023), averaged over the reel or the programme,
// then the playback systems worked out once on that average. It shows what
// the whole reel does on average; the verdict itself rests on every
// short-term value (see Verdict). Blocks are summed in bins of 0.25 dB of
// bass level. Portable C++17.

#pragma once

#include "LfeEngine.h"
#include "PlaybackSim.h"

#include <map>

namespace subguard
{

class IntegratedBass
{
public:
    static constexpr double heardGate = 0.5;            // absolute gate: share of listeners who hear the bass
    static constexpr double binDb = 0.25;

    /** One block: the analysis (its matrix) and what the simulator made of it (for the gates). */
    void add (const Analysis& a, const Translation& t, double blockSeconds);

    /** Another reel's blocks, for the programme. */
    void merge (const IntegratedBass& other);

    /** The averaged analysis of the blocks heard, and their mean bass level; false when none was heard. */
    bool integrated (Analysis& out, double& gateDb, double& seconds) const;

private:
    struct Bin
    {
        double seconds = 0.0, power = 0.0;      // time and summed bass power (linear, from dB SPL)
        Analysis::Matrix sum;                    // time-weighted sums
    };

    std::map<int, Bin> bins;
    std::vector<double> grid;
    double windowSeconds = 1.0;
};

} // namespace subguard
