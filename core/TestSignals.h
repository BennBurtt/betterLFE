// Test signals for SubGUARD: the 22 checks of the analysis (score, alerts,
// transients). Used by the conformance vectors (core/Conformance), the engine
// tests and the test file generator (tools/TestFiles.cpp). Made at 48 kHz, in
// the order L, R, C, LFE (surrounds silent).
// Portable C++17.

#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace subguard
{

struct TestFrame { double l = 0, r = 0, c = 0, lfe = 0; };

struct TestScene
{
    std::string file, title, lookFor;       // English
    double seconds = 20.0;                  // length of one pass; the app loops it
    std::function<std::function<TestFrame (double)>()> make;     // a fresh generator: t in seconds (t < 0: silence)
};

struct TestSignals
{
    static constexpr int sampleRate = 48000;
    static const std::vector<TestScene>& all();
};

} // namespace subguard
