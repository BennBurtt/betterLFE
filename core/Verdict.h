// The verdict of a reel or a programme: does its bass pass, LFE against LCR?
//
// Built as the loudness standards build theirs, so that a reel is judged the
// way a mixer already knows:
//
//   - the score is measured every 0.1 s on spectra averaged over the
//     equivalent of 3 s (LfeEngine Settings::tauSimulation): the
//     "short-term" of EBU Tech 3341 (updates at 10 Hz at least, 3 s window);
//   - absolute gate: blocks whose bass nobody hears do not count, as the
//     -70 LUFS gate of ITU-R BS.1770-5 leaves out silence. The bass is heard
//     when at least half the listeners hear it: the ISO 226:2023 threshold is
//     that of the median otologically normal listener (ISO 28961);
//   - relative gate: short-term values more than 20 dB below the reel's mean
//     bass level are left out, the -20 LU relative gate of EBU Tech 3342
//     (loudness range), so that a whisper of bass under a quiet scene does
//     not decide for the reel;
//   - statistic: the 10th percentile of what is left, the lower percentile of
//     EBU Tech 3342. A short excursion does not fail a reel; a fault lasting
//     more than a tenth of the bass time does;
//   - pass: that percentile is 100, rounded (99.5 or more), i.e. on every
//     playback system of a conforming 3.1 cinema the bass stays within the
//     tolerance chosen (SMPTE ST 202 / RP 2096-1: 3, 2 or 1 dB);
//   - each reel on its own, then the programme as a whole, every reel's
//     short-term values together (as EBU Tech 3342 measures a programme).
//
// Portable C++17.

#pragma once

#include <vector>

namespace subguard
{

class Verdict
{
public:
    static constexpr double heardGate = 0.5;            // absolute gate: share of listeners who hear the bass (ISO 226 / ISO 28961, median listener)
    static constexpr double relativeGateDb = -20.0;     // EBU Tech 3342, relative gate
    static constexpr double percentile = 0.10;          // EBU Tech 3342, lower percentile
    static constexpr double passScore = 99.5;           // 100 once rounded: within the tolerance everywhere

    // The ceiling of a short-term value, as EBU R 128 s1 caps short-term loudness at the target + 5 LU:
    // no short-term (3 s) change beyond 5 dB on any conforming system, in any band heard
    static constexpr double maxShortTermDb = 5.0;

    struct ShortTerm
    {
        double score = 100.0;
        double levelDb = -300.0;    // bass level, dB SPL
    };

    struct Result
    {
        bool hasBass = false;       // false: no short-term value passed the gates, nothing to judge
        bool pass = true;
        double score = 100.0;       // the 10th percentile of the gated short-term scores
        double gateDb = -300.0;     // the relative gate applied, dB SPL
        double gatedSeconds = 0.0;  // time the verdict rests on
        double belowSeconds = 0.0;  // of which under the pass score

        // The two criteria, as R 128: integrated within the tolerance, and no short-term value over the ceiling
        bool integratedPass = true, ceilingPass = true;
        double ceilingScore = 100.0;        // the lowest short-term score with the ceiling (5 dB) as tolerance
        double ceilingAt = -1.0;            // where (timeline seconds)
        double overCeilingSeconds = 0.0;    // time over the ceiling
    };

    explicit Verdict (double blockSeconds = 0.1) : blockSeconds (blockSeconds) {}

    /** One short-term value (every blockSeconds): the score, and whether and how loud the bass is heard. */
    void add (double score, bool hasBass, double heard, double splDb)
    {
        if (hasBass && heard >= heardGate)
            values.push_back ({ score, splDb });
    }

    /** The short-term values that pass the absolute gate, in time order. */
    const std::vector<ShortTerm>& shortTerm() const     { return values; }

    /** Applies the relative gate and the percentile. */
    static Result evaluate (const std::vector<ShortTerm>& values, double blockSeconds);
    Result result() const                               { return evaluate (values, blockSeconds); }

    double block() const                                { return blockSeconds; }

private:
    double blockSeconds;
    std::vector<ShortTerm> values;
};

} // namespace subguard
