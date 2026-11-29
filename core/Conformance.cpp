#include "Conformance.h"

#include <algorithm>
#include <cmath>

namespace subguard
{

const std::vector<ConformanceVector>& Conformance::vectors()
{
    using E = ConformanceVector::Expect;

    // Measured with the defaults of this version (level Medium, the reference); the tolerance covers the
    // differences between compilers and processors, not changes of the method. Inconclusive: values under
    // 50 as measured, none proven with the measurement uncertainty (Verdict, JCGM 106).
    static const std::vector<ConformanceVector> table {
        { "01_clean_mix",                      E::pass,           93.8, 2.0 },
        { "02_lfe_copies_centre",              E::fail,            0.0, 2.0 },
        { "03_lfe_inverted_copy",              E::fail,            0.0, 2.0 },
        { "04_lfe_copy_5ms_late",              E::fail,            0.0, 2.0 },
        { "05_lfe_only",                       E::fail,            0.0, 2.0 },
        { "06_lfe_6dB_above_screen",           E::fail,           38.9, 2.0 },
        { "07_lfe_equal_unrelated",            E::inconclusive,           49.5, 2.0 },
        { "08_lfe_partly_shared",              E::fail,           29.9, 2.0 },
        { "09_per_channel",                    E::inconclusive,           83.7, 2.0 },
        { "10_overlap_60_120",                 E::inconclusive,           49.5, 2.0 },
        { "11_transients_aligned",             E::fail,            0.0, 2.0 },
        { "12_transients_lfe_12ms_late",       E::fail,            0.0, 2.0 },
        { "13_transients_lfe_6ms_early",       E::fail,            0.0, 2.0 },
        { "14_transients_inverted",            E::fail,            0.0, 2.0 },
        { "15_transients_very_quiet",          E::nothingToJudge, 100.0, 0.0 },
        { "16_transients_low_boom_under_bed",  E::fail,            0.0, 2.0 },
        { "17_level_calibration",              E::fail,            0.0, 2.0 },
        { "18_silence",                        E::nothingToJudge, 100.0, 0.0 },
        { "19_music_kick_in_lfe_12ms_late",    E::fail,            0.0, 2.0 },
        { "20_music_kick_in_lfe_inverted",     E::fail,            0.0, 2.0 },
        { "21_music_kick_not_in_lfe",          E::fail,            0.0, 2.0 },
        { "22_unlike_lfe_send_200ms_late",     E::fail,            3.6, 2.0 },
    };

    return table;
}

ReelReport Conformance::run (const TestScene& scene, const ReelSettings& settings)
{
    const double sampleRate = TestSignals::sampleRate;
    const long long frames = (long long) std::llround ((scene.seconds + leadInSeconds) * sampleRate);
    auto generate = scene.make();
    long long position = 0;

    const auto pull = [&] (float* out, int maxFrames)
    {
        const int n = (int) std::min ((long long) maxFrames, frames - position);

        for (int i = 0; i < n; ++i, ++position)
        {
            const double t = (double) position / sampleRate - leadInSeconds;
            const auto f = t < 0.0 ? TestFrame {} : generate (t);
            out[i * numChannels + chL] = (float) f.l;
            out[i * numChannels + chC] = (float) f.c;
            out[i * numChannels + chR] = (float) f.r;
            out[i * numChannels + chLFE] = (float) f.lfe;
        }

        return n;
    };

    return OfflineAnalyzer::analyse (scene.file, sampleRate, 0.0, frames, pull, settings);
}

ConformanceVector::Expect ConformanceVector::found (const ReelReport& r)
{
    return ! r.verdict.hasBass ? Expect::nothingToJudge
         : r.verdict.pass ? Expect::pass : r.verdict.inconclusive ? Expect::inconclusive : Expect::fail;
}

bool Conformance::meets (const ReelReport& r, const ConformanceVector& expected)
{
    return ConformanceVector::found (r) == expected.verdict && std::abs (r.verdict.integratedScore - expected.score) <= expected.tolerance + 1e-9;
}

const char* Conformance::name (ConformanceVector::Expect e)
{
    return e == ConformanceVector::Expect::pass ? "pass" : e == ConformanceVector::Expect::fail ? "fail"
         : e == ConformanceVector::Expect::inconclusive ? "inconclusive" : "nothing to judge";
}

} // namespace subguard
