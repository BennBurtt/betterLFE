// The verdict of a reel or a programme: does its bass pass, LFE against LCR?
//
// Only sourced numbers, no aggregation borrowed from loudness metering:
//
//   - the score is read every 0.1 s on spectra averaged over the equivalent
//     of 3 s (LfeEngine Settings::tauSimulation, the short-term window of
//     EBU Tech 3341, a measurement convention);
//   - a value counts when the median listener hears its bass (the threshold of
//     the ear, Moore's model; the median listener, ISO 28961); bass nobody hears
//     cannot fail;
//   - the limit: 50 once rounded, i.e. on every playback system of a
//     conforming 3.1 cinema, and in the downmix without LFE (a hypothesis, the
//     user's choice), the bass heard stays within the tolerance (SMPTE ST 202:
//     2 dB at the reference level Medium, scored 50). No percentile, no averaging over the reel, no
//     ceiling: no standard says how long a bass may leave its tolerance;
//   - the decision rule, with the measurement uncertainty (JCGM 106:2012,
//     ISO 14253-1:2017): each value is also read with what the ear hears moved by
//     its expanded uncertainty U (k = 2, PlaybackSimulator::expandedUncertaintyDb),
//     toward conformity (upper) and away from it (lower). Fail: non-conformity
//     proven, a value under 50 even with U toward conformity (guarded
//     rejection, JCGM 106 8.3.3). Pass: every value at 50 or more as measured
//     (simple acceptance, JCGM 106 8.2). Inconclusive: values under 50 as
//     measured, none proven (the zone of uncertainty of ISO 14253-1).
//     Conformity proven on the other side (every lower value at 50 or more) is
//     not required: at 20-30 Hz U is 2.7 dB against a 2 dB tolerance, and even
//     a clean mix could not prove it.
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
    static constexpr double heardGate = 0.5;            // a value counts when the median listener hears the bass (the ear's threshold, ISO 28961)
    static constexpr double passScore = 49.5;           // 50 once rounded: the tolerance (SMPTE ST 202)
    static constexpr double perfectScore = 74.5;        // under 75 (1 dB at Medium): within the norms, not perfect (orange)

    struct ShortTerm
    {
        double score = 100.0;
        double levelDb = -300.0;    // bass level, dB SPL
        double upper = 100.0, lower = 100.0;    // the score with the uncertainty taken toward and against conformity
    };

    struct Result
    {
        bool hasBass = false;       // false: no bass heard, nothing to judge
        bool noLfe = false;         // nothing to judge because there is no LFE (Translation::noLfe)
        bool pass = true;           // every value at 50 or more as measured
        bool inconclusive = false;  // values under 50, none proven out of tolerance with the uncertainty
        double score = 100.0;       // the lowest short-term score that counts
        double gatedSeconds = 0.0;  // time the verdict rests on
        double belowSeconds = 0.0;  // of which under 50 as measured
        double refusedSeconds = 0.0;    // of which under 50 even with the uncertainty toward conformity (proven)
        double doubtSeconds = 0.0;      // of which under 50 as measured, not proven (within the uncertainty)
        double provenSeconds = 0.0;     // time at 50 or more even with the uncertainty against conformity (for information)
        double integratedScore = 100.0;     // for information: the systems worked out on the whole reel integrated
    };

    explicit Verdict (double blockSeconds = 0.1) : blockSeconds (blockSeconds) {}

    /** One short-term value (every blockSeconds): the score, and whether and how loud the bass is heard. */
    void add (double score, bool hasBass, double heard, double splDb)       { add (score, score, score, hasBass, heard, splDb); }

    void add (double score, double upper, double lower, bool hasBass, double heard, double splDb)
    {
        if (hasBass && heard >= heardGate)
            values.push_back ({ score, splDb, upper, lower });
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
