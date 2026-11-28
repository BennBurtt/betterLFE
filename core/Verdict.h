// The verdict of a reel or a programme: does its bass pass, LFE against LCR?
//
// Only sourced numbers, no aggregation borrowed from loudness metering:
//
//   - the score is read every 0.1 s on spectra averaged over the equivalent
//     of 3 s (LfeEngine Settings::tauSimulation, the short-term window of
//     EBU Tech 3341, a measurement convention);
//   - a value counts when the median listener hears its bass (ISO 226:2023,
//     the median otologically normal listener, ISO 28961); bass nobody hears
//     cannot fail;
//   - pass: every value that counts is 50 or more once rounded, i.e. on every
//     playback system of a conforming 3.1 cinema the bass stays within the
//     tolerance at all times (SMPTE ST 202: 2 dB at the reference level
//     Medium, scored 50), and nothing heard becomes inaudible without the LFE. No percentile, no averaging over the reel, no ceiling:
//     no standard says how long a bass may leave its tolerance.
//
// The integrated measurement (IntegratedBass) and the short-term statistics
// are reported for information. Portable C++17.

#pragma once

#include <vector>

namespace subguard
{

class Verdict
{
public:
    static constexpr double heardGate = 0.5;            // a value counts when the median listener hears the bass (ISO 226 / ISO 28961)
    static constexpr double passScore = 49.5;           // 50 once rounded: the tolerance (SMPTE ST 202) or the detectability limit
    static constexpr double perfectScore = 74.5;        // under 75 (1 dB at Medium): within the norms, not perfect (orange)

    struct ShortTerm
    {
        double score = 100.0;
        double levelDb = -300.0;    // bass level, dB SPL
    };

    struct Result
    {
        bool hasBass = false;       // false: no bass heard, nothing to judge
        bool pass = true;
        double score = 100.0;       // the lowest short-term score that counts
        double gatedSeconds = 0.0;  // time the verdict rests on
        double belowSeconds = 0.0;  // of which out of tolerance
        double integratedScore = 100.0;     // for information: the systems worked out on the whole reel integrated
    };

    explicit Verdict (double blockSeconds = 0.1) : blockSeconds (blockSeconds) {}

    /** One short-term value (every blockSeconds): the score, and whether and how loud the bass is heard. */
    void add (double score, bool hasBass, double heard, double splDb)
    {
        if (hasBass && heard >= heardGate)
            values.push_back ({ score, splDb });
    }

    /** The short-term values that count, in time order. */
    const std::vector<ShortTerm>& shortTerm() const     { return values; }

    static Result evaluate (const std::vector<ShortTerm>& values, double blockSeconds);
    Result result() const                               { return evaluate (values, blockSeconds); }

    double block() const                                { return blockSeconds; }

private:
    double blockSeconds;
    std::vector<ShortTerm> values;
};

} // namespace subguard
