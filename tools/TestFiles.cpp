// Writes a set of 5.1 test files for SubGUARD and measures each of them with
// the analysis engine, so that the read-out to expect is known.
//
//   subguard_testfiles <output folder>
//
// Files are 48 kHz, 24-bit WAV, channel order L R C LFE Ls Rs (the "5.1 ITU"
// format of the app). The surrounds are silent.

#include "../core/AlertTracker.h"
#include "../core/Conformance.h"
#include "../core/LfeEngine.h"
#include "../core/PlaybackSim.h"
#include "../core/TestSignals.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace subguard;

namespace
{
    constexpr double pi = 3.14159265358979323846;
    constexpr int sampleRate = 48000;
    constexpr double leadIn = 1.0;          // seconds of silence before the signal

    using Frame = TestFrame;
    using Scene = TestScene;

    void writeWav (const std::string& path, const std::vector<float>& interleaved6)
    {
        FILE* f = std::fopen (path.c_str(), "wb");

        if (f == nullptr)
        {
            std::fprintf (stderr, "cannot write %s\n", path.c_str());
            return;
        }

        const uint32_t channels = 6, bytes = 3, dataSize = (uint32_t) interleaved6.size() * bytes;
        const auto u32 = [f] (uint32_t v) { std::fwrite (&v, 4, 1, f); };
        const auto u16 = [f] (uint16_t v) { std::fwrite (&v, 2, 1, f); };

        std::fwrite ("RIFF", 1, 4, f);  u32 (4 + 8 + 40 + 8 + dataSize);
        std::fwrite ("WAVE", 1, 4, f);
        std::fwrite ("fmt ", 1, 4, f);  u32 (40);
        u16 (0xfffe);                                   // WAVE_FORMAT_EXTENSIBLE
        u16 ((uint16_t) channels);
        u32 ((uint32_t) sampleRate);
        u32 ((uint32_t) sampleRate * channels * bytes);
        u16 ((uint16_t) (channels * bytes));
        u16 (24);
        u16 (22);                                       // extension size
        u16 (24);                                       // valid bits
        u32 (0x3f);                                     // FL FR FC LFE BL BR
        const unsigned char pcmGuid[16] = { 1, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 };
        std::fwrite (pcmGuid, 1, 16, f);
        std::fwrite ("data", 1, 4, f);  u32 (dataSize);

        std::vector<unsigned char> out (interleaved6.size() * bytes);

        for (size_t i = 0; i < interleaved6.size(); ++i)
        {
            const auto v = (int32_t) std::lround (std::clamp ((double) interleaved6[i], -1.0, 1.0) * 8388607.0);
            out[i * 3] = (unsigned char) (v & 0xff);
            out[i * 3 + 1] = (unsigned char) ((v >> 8) & 0xff);
            out[i * 3 + 2] = (unsigned char) ((v >> 16) & 0xff);
        }

        std::fwrite (out.data(), 1, out.size(), f);
        std::fclose (f);
    }

    //==========================================================================
    struct Reading
    {
        bool hasBass = false;
        double balanceDb = 0;                        // the LFE against the screen (the score comes from the reel analysis)
        std::array<double, 3> correlation {};       // L, C, R: mean over 30-100 Hz
        std::array<double, 3> alert {};             // speaker indicator levels
        std::string transients = "none";
        double peak = 0.0;
    };

    Reading measure (const std::vector<float>& interleaved6)
    {
        LfeEngine engine (sampleRate);
        PlaybackSimulator simulator;
        AlertTracker tracker;
        AlertTracker::Options options;
        Settings settings;
        Reading r;

        const size_t frames = interleaved6.size() / 6, block = 800;
        std::vector<float> four (block * 4);
        std::vector<double> delays, attackDelays;
        int mixAttacks = 0, inLfe = 0, inverted = 0;
        double balanceSum = 0;
        std::array<double, 3> correlationSum {}, alertSum {};
        int averaged = 0;

        for (size_t pos = 0; pos + block <= frames; pos += block)
        {
            for (size_t i = 0; i < block; ++i)
            {
                const float* in = &interleaved6[(pos + i) * 6];
                four[i * 4 + chL] = in[0];
                four[i * 4 + chR] = in[1];
                four[i * 4 + chC] = in[2];
                four[i * 4 + chLFE] = in[3];
                r.peak = std::max ({ r.peak, (double) std::abs (in[0]), (double) std::abs (in[1]),
                                     (double) std::abs (in[2]), (double) std::abs (in[3]) });
            }

            engine.push (four.data(), (int) block);

            if (! engine.analyze (settings))
                continue;

            tracker.update (engine.result(), options, (double) block / sampleRate);

            for (const auto& e : engine.takeTransientEvents())
            {
                ++mixAttacks;

                if (! e.inLfe)
                    continue;

                ++inLfe;

                if (e.match > 0.5)
                {
                    delays.push_back (e.delayMs);
                    inverted += std::abs (e.phase) > 2.0 * pi / 3.0;
                }
                else if (e.lfeAttack)
                    attackDelays.push_back (e.attackDelayMs);
            }

            // read-outs averaged over the last four seconds of the file
            if (pos + (size_t) (4 * sampleRate) >= frames)
            {
                const auto t = simulator.compute (engine.result(), PlaybackSimulator::Level::medium);
                const auto& a = engine.result();
                r.hasBass = r.hasBass || t.hasBass;

                if (t.hasBass)
                    balanceSum += t.lfeBalanceDb;

                for (size_t c = 0; c < 3; ++c)
                {
                    double sum = 0.0;
                    int n = 0;

                    for (size_t g = 0; g < a.grid.size(); ++g)
                        if (a.grid[g] >= 30.0 && a.grid[g] <= 100.0)
                        {
                            sum += tracker.curves[c][g];
                            ++n;
                        }

                    correlationSum[c] += sum / std::max (n, 1);
                    alertSum[c] += tracker.speakerLevel[c];
                }

                ++averaged;
            }
        }

        const double n = std::max (averaged, 1);
        r.balanceDb = balanceSum / n;

        for (size_t c = 0; c < 3; ++c)
        {
            r.correlation[c] = correlationSum[c] / n;
            r.alert[c] = alertSum[c] / n;
        }

        if (mixAttacks > 0)
        {
            char buffer[160];
            std::sort (delays.begin(), delays.end());

            std::sort (attackDelays.begin(), attackDelays.end());

            if (delays.empty() && ! attackDelays.empty())
                std::snprintf (buffer, sizeof (buffer), "%d attacks in the mix, %d of them in the LFE: LFE attack about %+.0f ms (unlike sound)",
                               mixAttacks, inLfe, attackDelays[attackDelays.size() / 2]);
            else if (delays.empty())
                std::snprintf (buffer, sizeof (buffer), "%d attacks in the mix, %d of them in the LFE", mixAttacks, inLfe);
            else
                std::snprintf (buffer, sizeof (buffer), "%d attacks in the mix, %d of them in the LFE: LFE %+.1f ms%s", mixAttacks, inLfe,
                               delays[delays.size() / 2], inverted * 2 > (int) delays.size() ? ", inverted" : "");

            r.transients = buffer;
        }

        return r;
    }


}

//==============================================================================
int main (int argc, char** argv)
{
    const std::string folder = argc > 1 ? argv[1] : ".";

    // The signals, shared with the app (core/TestSignals.cpp)
    std::vector<Scene> scenes (TestSignals::all().begin(), TestSignals::all().end());

    //==========================================================================
    const std::string notes = folder + "/README.txt";
    FILE* readme = std::fopen (notes.c_str(), "w");

    if (readme == nullptr)
    {
        std::fprintf (stderr, "cannot write into %s (does the folder exist?)\n", folder.c_str());
        return 1;
    }

    std::fprintf (readme, "SubGUARD test files\n===================\n\n"
                          "48 kHz, 24-bit, 5.1 in the order L R C LFE Ls Rs: choose the format \"5.1 ITU\" in the app.\n"
                          "Each file starts with one second of silence. Loop a file for a steadier read-out.\n"
                          "Default settings assumed: listening at 85 dB(C), transient check switched on (Transients panel), level Medium (the reference), both polarities, LFE +10 dB box checked.\n"
                          "\"Score\" is the file analysed as a reel (File > Analyse files), the same calculation as the live display: the mean and the lowest short-term score,\n"
                          "then each judge's mean score (playback systems, downmix without LFE, subwoofer 1 to 3 dB off).\n"
                          "\"Verdict\": pass when every short-term value heard stays within the tolerance; fail when one leaves it even with the uncertainty in its favour;\n"
                          "inconclusive in between. The integrated score is given for information.\n\n");

    std::printf ("%-36s %9s %7s %7s %7s %7s   %-17s %s\n", "file", "mean/low", "systems", "downmix", "sub", "LFE dB", "corr L / C / R", "transients");

    for (const auto& scene : scenes)
    {
        const auto frames = (size_t) ((scene.seconds + leadIn) * sampleRate);
        std::vector<float> audio (frames * 6, 0.0f);
        auto generate = scene.make();

        for (size_t i = (size_t) (leadIn * sampleRate); i < frames; ++i)
        {
            const auto f = generate ((double) i / sampleRate - leadIn);
            audio[i * 6] = (float) f.l;
            audio[i * 6 + 1] = (float) f.r;
            audio[i * 6 + 2] = (float) f.c;
            audio[i * 6 + 3] = (float) f.lfe;
        }

        writeWav (folder + "/" + scene.file + ".wav", audio);
        const auto m = measure (audio);

        // The verdict, through the offline analysis, and the conformance vector it must meet
        const auto reel = Conformance::run (scene);
        const auto& vectors = Conformance::vectors();
        const auto expected = std::find_if (vectors.begin(), vectors.end(), [&] (const ConformanceVector& v) { return v.file == scene.file; });
        char verdict[200];
        std::snprintf (verdict, sizeof (verdict), "%s, integrated (information) %.1f%s",
                       ! reel.verdict.hasBass ? "nothing to judge (score 100)" : reel.verdict.pass ? "PASS" : reel.verdict.inconclusive ? "INCONCLUSIVE" : "FAIL",
                       reel.verdict.integratedScore,
                       expected == vectors.end() ? " (no conformance vector)"
                                                 : (Conformance::meets (reel, *expected) ? " (meets its conformance vector)" : " (DOES NOT MEET its conformance vector)"));

        // The score as the report (and the live display) work it out: the reel's short-term values
        char score[32] = "100", detail[200] = "nothing to judge";
        const auto judge = [] (double cost) { return 100.0 * (1.0 - std::clamp (cost, 0.0, 1.0)); };

        if (reel.verdict.hasBass)
        {
            std::snprintf (score, sizeof (score), "%.0f/%.0f", reel.robustnessMean, reel.robustnessMin);
            std::snprintf (detail, sizeof (detail), "playback systems %.0f, downmix without LFE %.0f, subwoofer 1 to 3 dB off %.0f; LFE %+.1f dB against the screen",
                           judge (reel.meanInteraction), judge (reel.meanDependence), judge (reel.meanLevelDependence), m.balanceDb);
        }

        std::printf ("%-36s %9s %7.0f %7.0f %7.0f %+7.1f   %+.2f %+.2f %+.2f  %s  [%s]\n", scene.file.c_str(), score,
                     reel.verdict.hasBass ? judge (reel.meanInteraction) : 100.0, reel.verdict.hasBass ? judge (reel.meanDependence) : 100.0,
                     reel.verdict.hasBass ? judge (reel.meanLevelDependence) : 100.0, m.balanceDb,
                     m.correlation[0], m.correlation[1], m.correlation[2], m.transients.c_str(), verdict);

        std::fprintf (readme, "%s.wav\n  %s\n  Look for: %s\n  Verdict: %s\n  Score (mean/lowest): %s%s%s\n            correlation L %+.2f, C %+.2f, R %+.2f; speaker alerts L %.0f %%, C %.0f %%, R %.0f %%\n"
                              "            transients: %s\n            peak level %.1f dBFS\n\n",
                      scene.file.c_str(), scene.title.c_str(), scene.lookFor.c_str(), verdict, score, "; ", detail,
                      m.correlation[0], m.correlation[1], m.correlation[2],
                      100.0 * m.alert[0], 100.0 * m.alert[1], 100.0 * m.alert[2], m.transients.c_str(),
                      20.0 * std::log10 (m.peak + 1e-12));
    }

    std::fclose (readme);
    std::printf ("\n%zu files and README.txt written to %s\n", scenes.size(), folder.c_str());

    return 0;
}
