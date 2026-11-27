// Integrated measurement of the bass, built as integrated loudness is
// (ITU-R BS.1770-5, EBU R 128):
//
//   - blocks every 0.1 s (EBU Tech 3341: at least 10 Hz), each carrying the
//     cross-spectral matrix of L, C, R and the LFE;
//   - absolute gate: a block counts when at least half the listeners hear its
//     bass (ISO 226:2023 threshold, the median listener: the counterpart of
//     the -70 LKFS gate, which leaves out silence);
//   - relative gate: blocks more than 10 dB under the power mean of the
//     blocks kept by the absolute gate are left out (BS.1770: -10 LU);
//   - the matrices of the blocks kept are averaged (a power mean, as BS.1770
//     averages mean squares), and the playback systems are worked out once on
//     that average: the integrated score of the programme;
//   - verdict as R 128 judges integrated loudness against its target: every
//     system's integrated change within the tolerance (target 0 dB, +/- 2 dB at
//     the reference level Medium) is a pass.
//
// The relative gate needs the mean of the whole programme: as loudness meters
// do, blocks are summed into bins of 0.25 dB of bass level, and the gate is
// applied to the bins at the end. Portable C++17.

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
    static constexpr double relativeGateDb = -10.0;     // ITU-R BS.1770-5, relative gate of integrated loudness
    static constexpr double binDb = 0.25;

    /** One block: the analysis (its matrix) and what the simulator made of it (for the gates). */
    void add (const Analysis& a, const Translation& t, double blockSeconds);

    /** Another reel's blocks, for the programme. */
    void merge (const IntegratedBass& other);

    /** The gated, averaged analysis; false when no block passed the gates. */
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
