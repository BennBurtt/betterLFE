// Conformance vectors: the built-in test signals (TestSignals), each with the
// verdict and the score an implementation must find, and the tolerance on it.
//
// They play the part that Annex B plays in ISO 532-1 or the test signals of
// EBU Tech 3341 / 3342 for loudness meters: anyone can generate the same
// signals (the files written by subguard_testfiles, or the built-in signals),
// run them through the offline analysis with the default settings, and must
// read the same verdict and a score within the tolerance. A change to the
// algorithm that moves one of them shows up in the tests, and is either a
// bug or a change of the standard, documented and dated.
//
// Default settings: listening level 85 dB(C), level Medium (the reference), LFE as heard
// (+10 dB in band), one second of silence before each signal. Portable C++17.

#pragma once

#include "OfflineAnalysis.h"
#include "TestSignals.h"

#include <string>
#include <vector>

namespace subguard
{

struct ConformanceVector
{
    enum class Expect { pass, fail, inconclusive, nothingToJudge };
    static Expect found (const ReelReport&);

    std::string file;           // TestScene::file
    Expect verdict;
    double score;               // integrated score (stable: the lowest short-term value is not)
    double tolerance;           // allowed difference on the score, points
};

class Conformance
{
public:
    static constexpr double leadInSeconds = 1.0;

    /** The expected results, one a test signal. */
    static const std::vector<ConformanceVector>& vectors();

    /** Runs a test signal through the offline analysis, as a reel. */
    static ReelReport run (const TestScene& scene, const ReelSettings& settings = {});

    /** Whether a report meets a vector: same verdict, score within the tolerance. */
    static bool meets (const ReelReport& report, const ConformanceVector& expected);

    static const char* name (ConformanceVector::Expect e);
};

} // namespace subguard
