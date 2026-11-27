// The verdict of a reel or a programme: does its bass pass, LFE against LCR?
//
// Built as the loudness standards build theirs, so that a reel is judged the
// way a mixer already knows:
//
//   - the score is measured every 0.1 s and read through a 3 s window, the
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

#include <cstddef>
#include <vector>

namespace subguard
{

class Verdict
{
public:
    static constexpr double shortTermSeconds = 3.0;     // EBU Tech 3341, short-term window
    static constexpr double heardGate = 0.5;            // absolute gate: share of listeners who hear the bass (ISO 226 / ISO 28961, median listener)
    static constexpr double minGatedShare = 0.5;        // a short-term value needs half its window above the absolute gate
    static constexpr double relativeGateDb = -20.0;     // EBU Tech 3342, relative gate
    static constexpr double percentile = 0.10;          // EBU Tech 3342, lower percentile
    static constexpr double passScore = 99.5;           // 100 once rounded: within the tolerance everywhere

    struct ShortTerm
    {
        double score = 100.0;       // mean score over the window's heard blocks
        double levelDb = -300.0;    // power mean of their bass level, dB SPL
    };

    struct Result
    {
        bool hasBass = false;       // false: no short-term value passed the gates, nothing to judge
        bool pass = true;
        double score = 100.0;       // the 10th percentile of the gated short-term scores
        double gateDb = -300.0;     // the relative gate applied, dB SPL
        double gatedSeconds = 0.0;  // time the verdict rests on
        double belowSeconds = 0.0;  // of which under the pass score
    };

    explicit Verdict (double blockSeconds = 0.1);

    /** One measurement block (every blockSeconds): the score, and whether and how loud the bass is heard. */
    void add (double score, bool hasBass, double heard, double splDb);

    /** The short-term values that pass the absolute gate, in time order. */
    const std::vector<ShortTerm>& shortTerm() const     { return values; }

    /** Applies the relative gate and the percentile. */
    static Result evaluate (const std::vector<ShortTerm>& values, double blockSeconds);
    Result result() const                               { return evaluate (values, blockSeconds); }

    double block() const                                { return blockSeconds; }

private:
    struct Block { bool heard; double score, power; };

    double blockSeconds;
    size_t window;
    std::vector<Block> recent;      // the last `window` blocks, ring
    size_t next = 0, filled = 0;
    std::vector<ShortTerm> values;
};

} // namespace subguard
