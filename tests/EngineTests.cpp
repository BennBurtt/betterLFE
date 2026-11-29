#include <sstream>
// Accuracy checks of the analysis engine on synthetic signals.
// Plain executable: exits with 0 when every check passes.

#include "DeliverableChecks.h"
#include "EventLog.h"
#include "StageAlignment.h"
#include "OfflineAnalysis.h"
#include "Timecode.h"
#include "Verdict.h"
#include "Conformance.h"
#include "../core/ChannelGuess.h"
#include "../core/ChannelMetadata.h"
#include "../core/MooreLoudness.h"
#include "../core/AlertTracker.h"
#include "../core/AnalysisRunner.h"
#include "../core/Inertia.h"
#include "../core/LfeEngine.h"
#include "../core/Loudness532.h"
#include "../core/PlaybackSim.h"
#include "../core/RoomSim.h"
#include "../core/TestSignals.h"
#include <chrono>
#include <complex>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <set>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace subguard;

namespace
{
    constexpr double pi = 3.14159265358979323846;
    constexpr int sampleRate = 48000;
    constexpr int blockSize = 512;

    int failures = 0, checks = 0;

    void check (bool ok, const std::string& what, double value)
    {
        ++checks;

        if (! ok)
        {
            ++failures;
            std::printf ("  FAILED: %s (value %g)\n", what.c_str(), value);
        }
    }

    using Signal = std::vector<float>;

    Signal sine (double freq, double levelDb, double seconds)
    {
        Signal s ((size_t) (seconds * sampleRate));
        const double amp = std::pow (10.0, levelDb / 20.0);

        for (size_t i = 0; i < s.size(); ++i)
            s[i] = (float) (amp * std::sin (2.0 * pi * freq * (double) i / sampleRate));

        return s;
    }

    Signal noise (double seconds, unsigned seed)
    {
        std::mt19937 rng (seed);
        std::normal_distribution<double> dist (0.0, 0.1);
        Signal s ((size_t) (seconds * sampleRate));

        for (auto& v : s)
            v = (float) dist (rng);

        return s;
    }

    Signal scaled (const Signal& s, double gain)
    {
        Signal r (s);

        for (auto& v : r)
            v = (float) (v * gain);

        return r;
    }

    Signal sum (const Signal& a, const Signal& b)
    {
        Signal r (a);

        for (size_t i = 0; i < r.size(); ++i)
            r[i] += b[i];

        return r;
    }

    Signal delayed (const Signal& s, double seconds)
    {
        Signal r (s.size(), 0.0f);
        const auto n = (size_t) (seconds * sampleRate);
        std::copy (s.begin(), s.end() - (long) n, r.begin() + (long) n);
        return r;
    }

    // Low-frequency noise and the same noise shifted by 90 degrees
    void quadraturePair (double seconds, unsigned seed, Signal& a, Signal& b)
    {
        std::mt19937 rng (seed);
        std::uniform_real_distribution<double> phase (0.0, 2.0 * pi);
        const auto n = (size_t) (seconds * sampleRate);
        std::vector<double> x (n, 0.0), y (n, 0.0);

        for (double f = 12.0; f < 180.0; f += 0.37)
        {
            const double ph = phase (rng), w = 2.0 * pi * f / sampleRate;

            for (size_t i = 0; i < n; ++i)
            {
                x[i] += std::cos (w * (double) i + ph);
                y[i] += std::sin (w * (double) i + ph);
            }
        }

        a.resize (n);
        b.resize (n);

        for (size_t i = 0; i < n; ++i)
        {
            a[i] = (float) (0.005 * x[i]);
            b[i] = (float) (0.005 * y[i]);
        }
    }

    struct Scene
    {
        Signal l, c, r, lfe;

        size_t length() const
        {
            return std::max (std::max (l.size(), c.size()), std::max (r.size(), lfe.size()));
        }

        std::vector<float> interleaved() const
        {
            std::vector<float> d (length() * numChannels, 0.0f);
            const Signal* src[numChannels] = { &l, &c, &r, &lfe };

            for (int ch = 0; ch < numChannels; ++ch)
                for (size_t i = 0; i < src[ch]->size(); ++i)
                    d[i * numChannels + (size_t) ch] = (*src[ch])[i];

            return d;
        }
    };

    // Streams a scene like the audio callback would; `each` runs after every analysis.
    void run (LfeEngine& engine, const Scene& scene, const Settings& settings = {},
              const std::function<void (double)>& each = {}, size_t maxFrames = 0)
    {
        const auto data = scene.interleaved();
        size_t total = scene.length();

        if (maxFrames > 0)
            total = std::min (total, maxFrames);

        int block = 0;

        for (size_t pos = 0; pos < total; pos += blockSize, ++block)
        {
            engine.push (data.data() + pos * numChannels, (int) std::min ((size_t) blockSize, total - pos));

            if (block % 2 == 1 && engine.analyze (settings) && each)
                each ((double) pos / sampleRate);
        }
    }

    // Statistics of a per-grid quantity between two frequencies
    struct Range { double lo = 1e9, hi = -1e9, mean = 0; };

    Range over (const Analysis& a, const std::vector<double>& values, double fLo = 25.0, double fHi = 120.0)
    {
        Range r;
        int n = 0;

        for (size_t i = 0; i < a.grid.size(); ++i)
        {
            if (a.grid[i] < fLo || a.grid[i] > fHi)
                continue;

            r.lo = std::min (r.lo, values[i]);
            r.hi = std::max (r.hi, values[i]);
            r.mean += values[i];
            ++n;
        }

        r.mean /= std::max (n, 1);
        return r;
    }

    double peakDb (const std::vector<double>& db, const std::vector<double>& freqs, double* atFreq = nullptr, double maxFreq = 1e9)
    {
        double best = -1e9;

        for (size_t i = 0; i < db.size(); ++i)
        {
            if (freqs[i] <= maxFreq && db[i] > best)
            {
                best = db[i];

                if (atFreq != nullptr)
                    *atFreq = freqs[i];
            }
        }

        return best;
    }

    bool alerting (const Analysis& a, int pair, size_t i, double threshold = 0.5, double sigmas = AlertTracker::alertSigmas)
    {
        return std::abs (a.interaction[(size_t) pair][i] * a.gate[(size_t) pair][i])
                 > std::max (threshold, sigmas * a.sigma[(size_t) pair][i]);
    }
}

//==============================================================================
static void testFilterDesign()
{
    std::printf ("anti-alias filter\n");

    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        Decimator d (rate);
        const double fo = d.outputRate();
        check (std::abs (d.response (0.0) - 1.0) < 1e-9, "unity gain at DC", d.response (0.0));
        check (20.0 * std::log10 (d.response (150.0)) > -0.5, "flat up to 150 Hz", 20.0 * std::log10 (d.response (150.0)));

        double worst = -1e9;

        for (double f = fo - 150.0; f < rate / 2.0; f *= 1.01)
            worst = std::max (worst, 20.0 * std::log10 (d.response (f) + 1e-300));

        check (worst < -89.9, "stop band 90 dB down", worst);
    }
}

static void testLevels()
{
    std::printf ("level accuracy\n");

    for (double window : { 0.5, 1.0, 2.0 })
    {
        for (double freq : { 20.0, 31.7, 63.3, 100.0, 149.0 })
        {
            LfeEngine e (sampleRate, window, 0.0);
            Scene s;
            s.lfe = sine (freq, -20.0, 4.0);
            run (e, s);

            double at = 0.0;
            const double level = peakDb (e.result().lfeDb, e.result().freqs, &at);
            check (std::abs (level + 20.0) < 0.4, "sine level reads -20 dB", level);
            check (std::abs (at - freq) < 0.3, "sine frequency", at);
        }
    }

    LfeEngine e (sampleRate, 1.0, -3.0);
    Scene s;
    s.l = s.c = s.r = sine (50.0, -20.0, 4.0);
    run (e, s);
    const double level = peakDb (e.result().facadeDb, e.result().freqs);
    check (std::abs (level - (-20.0 + 9.54 - 3.0)) < 0.4, "L+C+R sum with trim", level);
}

static void testAliasing()
{
    std::printf ("aliasing rejection\n");

    for (double freq : { 380.0, 450.0, 620.0, 1000.0, 5000.0 })
    {
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.lfe = sine (freq, 0.0, 3.0);
        run (e, s);
        const double level = peakDb (e.result().lfeDb, e.result().freqs, nullptr, 150.0);
        check (level < -80.0, "full-scale tone above the band stays out", level);
    }
}

static void testPhaseRelations()
{
    std::printf ("phase relations\n");
    const auto n = noise (8.0, 1);

    {
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = n;
        run (e, s);
        const auto& a = e.result();
        check (over (a, a.interaction[chL]).lo > 0.97, "identical: interaction +1", over (a, a.interaction[chL]).lo);
        check (over (a, a.coherence[chL]).lo > 0.97, "identical: coherence 1", over (a, a.coherence[chL]).lo);
        check (std::abs (over (a, a.interaction[chC]).hi) < 1e-6, "silent channel: 0", over (a, a.interaction[chC]).hi);
    }
    {
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = scaled (n, -1.0);
        s.lfe = n;
        run (e, s);
        const auto& a = e.result();
        check (over (a, a.interaction[chL]).hi < -0.97, "inverted: interaction -1", over (a, a.interaction[chL]).hi);

        std::vector<double> absPhase (a.phase[chL]);
        for (auto& v : absPhase) v = std::abs (v);
        check (over (a, absPhase).lo > pi - 0.05, "inverted: phase 180 deg", over (a, absPhase).lo);
    }
    {
        Scene s;
        quadraturePair (8.0, 2, s.l, s.lfe);
        LfeEngine e (sampleRate, 1.0, 0.0);
        run (e, s);
        const auto& a = e.result();

        std::vector<double> absInter (a.interaction[chL]), absPhase (a.phase[chL]);
        for (auto& v : absInter) v = std::abs (v);
        for (auto& v : absPhase) v = std::abs (std::abs (v) - pi / 2.0);

        check (over (a, absInter).hi < 0.1, "quadrature: no interaction", over (a, absInter).hi);
        check (over (a, a.coherence[chL]).lo > 0.9, "quadrature: still coherent", over (a, a.coherence[chL]).lo);
        check (over (a, absPhase).hi < 0.1, "quadrature: phase 90 deg", over (a, absPhase).hi);
    }
    {
        // 5 ms late: phase must follow -2.pi.f.delay (e.g. 90 deg at 50 Hz)
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = delayed (n, 0.005);
        s.lfe = n;
        run (e, s);
        const auto& a = e.result();
        double worst = 0.0;

        for (size_t i = 0; i < a.grid.size(); ++i)
            if (a.grid[i] >= 25.0 && a.grid[i] <= 90.0)
                worst = std::max (worst, std::abs (a.phase[chL][i] + 2.0 * pi * a.grid[i] * 0.005));

        check (worst < 0.06, "delay: phase slope", worst);
    }
}

static void testLevelBalanceAndPartial()
{
    std::printf ("level balance, partial correlation, mute\n");
    {
        const auto n = noise (8.0, 3);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = scaled (n, 0.1);
        s.lfe = n;
        run (e, s);
        const auto& a = e.result();
        const double expected = 2.0 * 0.1 / 1.01;
        const auto r = over (a, a.interaction[chL]);
        check (std::abs (r.lo - expected) < 0.02 && std::abs (r.hi - expected) < 0.02, "20 dB apart: interaction 0.2", r.mean);
        check (over (a, a.coherence[chL]).lo > 0.97, "20 dB apart: still coherent", over (a, a.coherence[chL]).lo);
    }
    {
        const auto a1 = noise (12.0, 4), b1 = noise (12.0, 5);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = sum (a1, b1);
        s.lfe = a1;
        Settings settings;
        settings.tauCorrelation = 4.0;
        run (e, s, settings);
        const auto& a = e.result();
        const double mean = over (a, a.interaction[chL], 40.0, 120.0).mean;
        check (std::abs (mean - 2.0 / 3.0) < 0.08, "half shared: interaction 2/3", mean);
    }
    {
        const auto n = noise (6.0, 6);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = n;
        Settings settings;
        settings.mute[chL] = true;
        run (e, s, settings);
        const auto& a = e.result();
        check (std::abs (over (a, a.interaction[chL]).hi) < 1e-6, "muted channel: 0", over (a, a.interaction[chL]).hi);
        check (peakDb (a.facadeDb, a.freqs) < -120.0, "muted channel leaves the sum", peakDb (a.facadeDb, a.freqs));
    }
    {
        // +10 dB on the LFE turns an equal-level pair into a 10 dB imbalance
        const auto n = noise (8.0, 7);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = n;
        Settings settings;
        settings.lfeGainDb = 10.0;
        run (e, s, settings);
        const auto& a = e.result();
        const double g = std::pow (10.0, 0.5), expected = 2.0 * g / (1.0 + g * g);
        check (std::abs (over (a, a.interaction[chL]).mean - expected) < 0.02, "LFE +10 dB weighting", over (a, a.interaction[chL]).mean);
    }
}

static void testChanceLevel()
{
    std::printf ("unrelated signals and onsets\n");
    long steadyHits = 0, steadyCount = 0, onsetHits = 0, onsetCount = 0;
    double zSum = 0.0;
    long zCount = 0;

    for (unsigned seed = 0; seed < 6; ++seed)
    {
        // 2 s of silence, then two unrelated sounds start together
        Scene s;
        s.l = delayed (noise (10.0, 10 + seed), 2.0);
        s.lfe = delayed (noise (10.0, 100 + seed), 2.0);
        LfeEngine e (sampleRate, 1.0, 0.0);

        run (e, s, {}, [&] (double t)
        {
            if (t < 2.05)
                return;

            const auto& a = e.result();

            for (size_t i = 0; i < a.grid.size(); ++i)
            {
                if (a.grid[i] < 20.0 || a.grid[i] > 150.0)
                    continue;

                const bool hit = alerting (a, chL, i);

                if (t < 4.0) { onsetHits += hit; ++onsetCount; }
                else
                {
                    steadyHits += hit;
                    ++steadyCount;
                    const double z = a.interaction[chL][i] / a.sigma[chL][i];
                    zSum += z * z;
                    ++zCount;
                }
            }
        });
    }

    const double steady = (double) steadyHits / (double) steadyCount;
    const double onset = (double) onsetHits / (double) onsetCount;
    const double zRms = std::sqrt (zSum / (double) zCount);
    check (steady < 0.01, "false alerts, steady state", steady);
    check (onset < 0.03, "false alerts, 2 s after an onset", onset);
    check (zRms > 0.6 && zRms < 1.2, "sigma matches the observed spread", zRms);
    std::printf ("  false alerts: %.2f %% steady, %.2f %% at onsets; spread / sigma = %.2f\n",
                 100.0 * steady, 100.0 * onset, zRms);

    // A truly shared signal must clear the chance level as fast as the frequency
    // allows: a few cycles are needed, so the low end takes longer.
    const auto detected = [] (double seconds, double fromHz)
    {
        Scene s;
        const auto n = delayed (noise (5.0, 60), 2.0);
        s.l = n;
        s.lfe = n;
        LfeEngine e (sampleRate, 1.0, 0.0);
        run (e, s, {}, {}, (size_t) ((2.0 + seconds) * sampleRate));
        const auto& a = e.result();
        int hits = 0, count = 0;

        for (size_t i = 0; i < a.grid.size(); ++i)
            if (a.grid[i] >= fromHz && a.grid[i] <= 150.0)
            {
                hits += alerting (a, chL, i);
                ++count;
            }

        return (double) hits / count;
    };

    check (detected (0.5, 50.0) > 0.9, "shared signal above 50 Hz detected within 0.5 s", detected (0.5, 50.0));
    check (detected (1.5, 20.0) > 0.9, "shared signal above 20 Hz detected within 1.5 s", detected (1.5, 20.0));
    check (detected (3.0, 8.0) > 0.9, "shared signal above 8 Hz detected within 3 s", detected (3.0, 8.0));
    std::printf ("  shared signal detected: %.0f %% above 50 Hz at 0.5 s, %.0f %% above 20 Hz at 1.5 s, %.0f %% above 8 Hz at 3 s\n",
                 100.0 * detected (0.5, 50.0), 100.0 * detected (1.5, 20.0), 100.0 * detected (3.0, 8.0));
}

static void testBlockSizeIndependence()
{
    std::printf ("block size independence\n");
    Scene s;
    s.l = noise (3.0, 7);
    s.r = scaled (s.l, -1.0);
    s.lfe = s.l;
    const auto data = s.interleaved();
    const auto total = s.length();

    LfeEngine a (sampleRate), b (sampleRate);
    a.push (data.data(), (int) total);
    a.analyze ({});

    std::mt19937 rng (0);
    std::uniform_int_distribution<int> sizes (1, 2000);

    for (size_t pos = 0; pos < total;)
    {
        const auto n = std::min ((size_t) sizes (rng), total - pos);
        b.push (data.data() + pos * numChannels, (int) n);
        pos += n;
    }

    b.analyze ({});
    double worst = 0.0;

    for (size_t i = 0; i < a.result().lfeDb.size(); ++i)
        worst = std::max (worst, std::abs (a.result().lfeDb[i] - b.result().lfeDb[i]));

    check (worst < 1e-9, "same result whatever the block size", worst);
}

static void testLowLevelAndLowFrequency()
{
    std::printf ("very low level, 5 Hz, level independence\n");
    const auto n = noise (10.0, 31);

    {
        // The same signal 100 dB down (about -120 dBFS RMS) must read exactly the same
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = scaled (n, 1e-5);
        s.lfe = scaled (n, 1e-5);
        run (e, s);
        const auto& a = e.result();
        check (over (a, a.correlation[chL], 6.0, 120.0).lo > 0.97, "-120 dBFS: correlation still +1", over (a, a.correlation[chL], 6.0, 120.0).lo);
        check (over (a, a.gate[chL], 6.0, 120.0).lo > 0.99, "-120 dBFS: not gated out", over (a, a.gate[chL], 6.0, 120.0).lo);
    }
    {
        // Unrelated signals at that level stay quiet
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = scaled (noise (10.0, 32), 1e-5);
        s.lfe = scaled (noise (10.0, 33), 1e-5);
        run (e, s);
        const auto& a = e.result();
        int hits = 0, count = 0;

        for (size_t i = 0; i < a.grid.size(); ++i)
            if (a.grid[i] >= 5.0 && a.grid[i] <= 150.0)
            {
                hits += std::abs (a.correlation[chL][i] * a.gate[chL][i]) > std::max (0.5, AlertTracker::alertSigmas * a.sigma[chL][i]);
                ++count;
            }

        check (hits == 0, "-120 dBFS unrelated: no alert", (double) hits / count);
    }
    {
        // LFE 30 dB below the screen channel: the correlation does not care, the interaction does
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = scaled (n, -0.0316);
        run (e, s);
        const auto& a = e.result();
        check (over (a, a.correlation[chL]).hi < -0.97, "LFE 30 dB lower, inverted: correlation -1", over (a, a.correlation[chL]).hi);
        check (std::abs (over (a, a.interaction[chL]).mean + 0.063) < 0.01, "LFE 30 dB lower: interaction -0.06", over (a, a.interaction[chL]).mean);

        // "Out of phase only" and its opposite case
        AlertTracker tracker;
        AlertTracker::Options o;
        o.outOfPhaseOnly = true;

        for (int i = 0; i < 20; ++i)
            tracker.update (a, o, 0.016);

        check (tracker.speakerLevel[0] > 0.9, "out-of-phase-only mode: inverted LFE alerts", tracker.speakerLevel[0]);
    }
    {
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = n;
        run (e, s);
        AlertTracker both, negative;
        AlertTracker::Options o;

        for (int i = 0; i < 20; ++i)
        {
            o.outOfPhaseOnly = false;
            both.update (e.result(), o, 0.016);
            o.outOfPhaseOnly = true;
            negative.update (e.result(), o, 0.016);
        }

        check (both.speakerLevel[0] > 0.9, "default mode: in-phase LFE alerts", both.speakerLevel[0]);
        check (negative.speakerLevel[0] < 1e-9, "out-of-phase-only mode: in-phase LFE is ignored", negative.speakerLevel[0]);
    }
    {
        // Down to 5 Hz
        LfeEngine e (sampleRate, 2.0, 0.0);
        Scene s;
        s.lfe = sine (6.0, -20.0, 8.0);
        run (e, s);
        double at = 0.0;
        const double level = peakDb (e.result().lfeDb, e.result().freqs, &at);
        check (std::abs (level + 20.0) < 0.3 && std::abs (at - 6.0) < 0.2, "6 Hz sine reads -20 dB", level);

        LfeEngine e2 (sampleRate, 2.0, 0.0);
        Scene s2;
        s2.l = n;
        s2.lfe = scaled (n, -1.0);
        run (e2, s2);
        const auto& a = e2.result();
        check (a.grid.front() <= 5.0, "analysis grid starts at 5 Hz or below", a.grid.front());
        check (over (a, a.correlation[chL], 5.0, 20.0).hi < -0.95, "5-20 Hz: inverted LFE reads -1", over (a, a.correlation[chL], 5.0, 20.0).hi);
    }
}

static void testTransients()
{
    std::printf ("transient detector\n");

    // A kick: pitch sweep 120 -> 45 Hz with a 2 ms attack
    const auto kicks = [] (double seconds, double offset, double gain)
    {
        Signal s ((size_t) (seconds * sampleRate), 0.0f);

        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sampleRate;

            for (double t0 = 1.0; t0 < seconds - 0.6; t0 += 0.9)
            {
                const double u = t - t0 - offset;

                if (u < 0.0)
                    continue;

                const double phase = 2.0 * pi * (45.0 * u + 75.0 * 0.03 * (1.0 - std::exp (-u / 0.03)));
                s[i] += (float) (gain * 0.5 * std::sin (phase) * std::exp (-u / 0.09) * (1.0 - std::exp (-u / 0.002)));
            }
        }

        return s;
    };

    // Events the app would act on: those whose match clears the default threshold.
    // Weaker ones (chance likeness of two unrelated noise floors) are reported
    // by the detector but never shown.
    const auto collect = [] (const Scene& scene)
    {
        LfeEngine e (sampleRate, 1.0, 0.0);
        std::vector<TransientEvent> all;
        const auto data = scene.interleaved();

        for (size_t pos = 0; pos < scene.length(); pos += blockSize)
        {
            e.push (data.data() + pos * numChannels, (int) std::min ((size_t) blockSize, scene.length() - pos));

            for (const auto& ev : e.takeTransientEvents())
                if (ev.inLfe && ev.match > 0.5)
                    all.push_back (ev);
        }

        return all;
    };

    const auto floorNoise = [] (unsigned seed) { return scaled (noise (6.0, seed), 0.01); };

    struct Case { const char* name; double offset, gain, expectedDelay; bool inverted; };

    for (const Case& c : { Case { "aligned", 0.0, 1.0, 0.0, false },
                           Case { "LFE 10 ms late", 0.010, 1.0, 10.0, false },
                           Case { "LFE 6 ms early", -0.006, 1.0, -6.0, false },
                           Case { "LFE 23.3 ms late", 0.0233, 1.0, 23.3, false },
                           Case { "polarity inverted", 0.0, -1.0, 0.0, true } })
    {
        Scene s;
        s.c = sum (kicks (6.0, 0.0, 1.0), floorNoise (1));
        s.lfe = sum (kicks (6.0, c.offset, c.gain), floorNoise (2));
        const auto events = collect (s);
        check (events.size() == 5, std::string (c.name) + ": one event per kick", (double) events.size());

        double worstDelay = 0.0, worstMatch = 1.0, worstPhase = 0.0;

        for (const auto& ev : events)
        {
            worstDelay = std::max (worstDelay, std::abs (ev.delayMs - c.expectedDelay));
            worstMatch = std::min (worstMatch, ev.match);
            worstPhase = std::max (worstPhase, std::abs (std::abs (ev.phase) - (c.inverted ? pi : 0.0)));
        }

        check (worstDelay < 0.5, std::string (c.name) + ": delay within 0.5 ms", worstDelay);
        check (events.empty() || events[0].delayUncertaintyMs < 1.0, std::string (c.name) + ": stated precision under 1 ms",
               events.empty() ? 0.0 : events[0].delayUncertaintyMs);
        check (worstMatch > 0.95, std::string (c.name) + ": transients recognised as the same", worstMatch);
        check (worstPhase < 0.5, std::string (c.name) + ": polarity", worstPhase);
    }

    {
        // A kick in L and in R in opposite polarity: it cancels in the downmix (L + R),
        // but is still found (in L - R) and lined up with the LFE
        Scene s;
        s.l = sum (kicks (6.0, 0.0, 1.0), floorNoise (3));
        s.r = sum (kicks (6.0, 0.0, -1.0), floorNoise (4));
        s.lfe = sum (kicks (6.0, 0.012, 1.0), floorNoise (5));
        const auto events = collect (s);
        double worst = events.empty() ? 1e9 : 0.0;

        for (const auto& ev : events)
            worst = std::max (worst, std::abs (ev.delayMs - 12.0));

        std::printf ("  kick in L and R in opposite polarity (gone from the downmix): %zu of 5 found, LFE +12 ms read within %.2f ms\n",
                     events.size(), worst);
        check (events.size() == 5 && worst < 0.5, "an attack cancelled in the downmix is still found and timed", (double) events.size());

        // The same with a loud centre above the bass (a voice-like 1 kHz tone): the cancellation
        // is judged below 200 Hz, so the centre does not hide it
        s.c = sine (1000.0, -6.0, 6.0);
        const auto withCentre = collect (s);
        std::printf ("  the same under a loud 1 kHz centre: %zu of 5 found\n", withCentre.size());
        check (withCentre.size() == 5, "a busy centre above the bass does not hide a bass cancelled in L + R", (double) withCentre.size());
    }

    {
        // 10 ms late: the pair would interact fully if aligned, and mostly cancels as it is
        Scene s;
        s.c = kicks (6.0, 0.0, 1.0);
        s.lfe = kicks (6.0, 0.010, 1.0);
        const auto events = collect (s);
        check (! events.empty() && events[0].interactionBest > 0.9, "late kick: full interaction once aligned",
               events.empty() ? 0.0 : events[0].interactionBest);
        check (! events.empty() && events[0].interactionNow < 0.2, "late kick: no longer sums in phase",
               events.empty() ? 0.0 : events[0].interactionNow);
    }
    {
        // The same kicks 84 dB down (peaks around -90 dBFS): found exactly the same
        Scene s;
        s.c = kicks (6.0, 0.0, 6.3e-5);
        s.lfe = kicks (6.0, 0.010, 6.3e-5);
        const auto events = collect (s);
        check (events.size() == 5, "kicks at -90 dBFS: all found", (double) events.size());

        for (const auto& ev : events)
            check (std::abs (ev.delayMs - 10.0) < 0.5 && ev.match > 0.95, "kicks at -90 dBFS: delay and match", ev.delayMs);
    }
    {
        // LFE 30 dB below the screen channel: still matched, whatever the balance
        Scene s;
        s.c = kicks (6.0, 0.0, 1.0);
        s.lfe = kicks (6.0, 0.010, 0.0316);
        const auto events = collect (s);
        check (events.size() == 5 && events[0].match > 0.95, "LFE 30 dB lower: transient still matched",
               events.empty() ? 0.0 : events[0].match);
        check (! events.empty() && events[0].interactionBest < 0.1, "LFE 30 dB lower: level-weighted value is small",
               events.empty() ? 0.0 : events[0].interactionBest);
    }
    {
        // A 28 Hz boom under a louder 60-190 Hz bed, both channels sharing the boom
        Signal booms ((size_t) (8.0 * sampleRate), 0.0f), bed = noise (8.0, 41);

        for (size_t i = 0; i < booms.size(); ++i)
        {
            const double t = (double) i / sampleRate;

            for (double t0 = 1.0; t0 < 7.0; t0 += 1.5)
            {
                const double u = t - t0;

                if (u >= 0.0)
                    booms[i] += (float) (0.5 * std::sin (2.0 * pi * 28.0 * u) * std::exp (-u / 0.25) * (1.0 - std::exp (-u / 0.03)));
            }
        }

        // crude 60 Hz high-pass of the bed, so it sits above the boom
        double lp = 0.0;

        for (auto& v : bed)
        {
            lp += 0.008 * (v - lp);
            v = (float) (4.0 * (v - lp));
        }

        Scene s;
        s.c = sum (booms, bed);
        s.lfe = delayed (booms, 0.008);
        const auto events = collect (s);
        int good = 0;

        for (const auto& ev : events)
            good += std::abs (ev.delayMs - 8.0) < std::max (1.5, 3.0 * ev.delayUncertaintyMs) && ev.match > 0.5;

        check (good >= 4, "28 Hz boom under a louder bed: found with the right delay", good);
    }
    {
        // Narrow-band thump under noise: the stated precision must cover the real error
        Signal thump ((size_t) (6.0 * sampleRate), 0.0f), late (thump.size(), 0.0f);

        for (size_t i = 0; i < thump.size(); ++i)
        {
            const double t = (double) i / sampleRate;

            for (double t0 = 1.0; t0 < 5.4; t0 += 0.9)
                for (int k = 0; k < 2; ++k)
                {
                    const double u = t - t0 - (k == 1 ? 0.010 : 0.0);

                    if (u >= 0.0)
                        (k == 1 ? late : thump)[i] += (float) (0.5 * std::sin (2.0 * pi * 50.0 * u) * std::exp (-u / 0.15)
                                                                 * (1.0 - std::exp (-u / 0.004)));
                }
        }

        Scene s;
        s.c = thump;
        s.lfe = sum (late, scaled (noise (6.0, 21), 12.0));    // about -15 dB of noise in the LFE band
        const auto events = collect (s);
        check (! events.empty(), "narrow-band thump: detected", (double) events.size());

        for (const auto& ev : events)
        {
            check (std::abs (ev.delayMs - 10.0) < 3.0 * ev.delayUncertaintyMs + 0.5, "narrow-band thump: error within the stated precision",
                   std::abs (ev.delayMs - 10.0) / (ev.delayUncertaintyMs + 1e-9));
            check (ev.delayUncertaintyMs > 1.0, "narrow-band thump: precision reported as poorer", ev.delayUncertaintyMs);
        }
    }
    {
        // Music: bass line in L, R and LFE, kick (thump and click) in the centre
        // on the beat, hi-hat in L and R off the beat. 12 s, 24 kicks, 24 hats.
        const auto scene = [] (bool lfeKick, double lfeDelay, double lfeGain, double kickLevel)
        {
            const auto n = (size_t) (12.0 * sampleRate);
            Scene s;
            s.l.assign (n, 0.0f); s.c.assign (n, 0.0f); s.r.assign (n, 0.0f); s.lfe.assign (n, 0.0f);
            std::mt19937 rng (7);
            std::normal_distribution<double> normal (0.0, 1.0);
            double low = 0.0, pad = 0.0;

            const auto thump = [] (double u)
            {
                if (u < 0.0)
                    return 0.0;

                const double phase = 2.0 * pi * (45.0 * u + 75.0 * 0.03 * (1.0 - std::exp (-u / 0.03)));
                return std::sin (phase) * std::exp (-u / 0.12) * (1.0 - std::exp (-u / 0.002));
            };

            for (size_t i = 0; i < n; ++i)
            {
                const double t = (double) i / sampleRate, beat = 0.5;
                const double onBeat = std::fmod (t, beat), offBeat = std::fmod (t + beat / 2.0, beat);
                const double click = onBeat < 0.004 ? normal (rng) * std::exp (-onBeat / 0.0012) : 0.0;
                const double white = normal (rng);
                low += 0.35 * (white - low);
                const double hat = offBeat < 0.05 ? (white - low) * std::exp (-offBeat / 0.012) : 0.0;
                pad += 0.02 * (normal (rng) - pad);
                const double bass = 0.25 * std::sin (2.0 * pi * 55.0 * t) * (0.7 + 0.3 * std::sin (2.0 * pi * 0.5 * t))
                                      + 0.1 * std::sin (2.0 * pi * 110.0 * t);
                s.l[i] = (float) (0.7 * bass + 0.15 * hat + 0.3 * pad);
                s.r[i] = (float) (0.7 * bass - 0.12 * hat + 0.3 * pad);
                s.c[i] = (float) (kickLevel * (0.5 * thump (onBeat) + 0.25 * click));
                s.lfe[i] = (float) (0.3 * 0.316 * std::sin (2.0 * pi * 55.0 * t + 1.0)
                                      + (lfeKick ? lfeGain * 0.316 * 0.5 * kickLevel * thump (std::fmod (t - lfeDelay + beat, beat)) : 0.0));
            }

            return s;
        };

        struct Count { int mix = 0, inLfe = 0, inverted = 0; double median = 0.0, spread = 0.0; };

        const auto run = [] (const Scene& s, double searchMs = 250.0, double release = 50.0)
        {
            LfeEngine e (sampleRate, 1.0, 0.0);
            TransientSettings tuning;
            tuning.searchMs = searchMs;
            tuning.release = release;
            e.setTransientSettings (tuning);
            const auto data = s.interleaved();
            std::vector<double> delays;
            Count c;

            for (size_t pos = 0; pos < s.length(); pos += blockSize)
            {
                e.push (data.data() + pos * numChannels, (int) std::min ((size_t) blockSize, s.length() - pos));

                for (const auto& ev : e.takeTransientEvents())
                {
                    ++c.mix;

                    if (ev.inLfe)
                    {
                        ++c.inLfe;
                        c.inverted += std::abs (ev.phase) > 2.0 * pi / 3.0;
                        delays.push_back (ev.delayMs);
                    }
                }
            }

            if (! delays.empty())
            {
                std::sort (delays.begin(), delays.end());
                c.median = delays[delays.size() / 2];
                c.spread = delays[delays.size() * 9 / 10] - delays[delays.size() / 10];
            }

            return c;
        };

        {
            const auto c = run (scene (true, 0.012, 1.0, 1.0));
            std::printf ("  music, LFE kick 12 ms late: %d attacks in the mix, %d in the LFE, %+.1f ms (10-90 %% spread %.1f ms)\n",
                         c.mix, c.inLfe, c.median, c.spread);
            check (c.mix >= 23 && c.mix <= 52, "music: the kicks of the mix are found", c.mix);

            // The hi-hats sit 20 dB under the click of the kick, a quarter of a second
            // after it: hidden by its tail at the default release, found with a short one
            const auto shortRelease = run (scene (true, 0.012, 1.0, 1.0), 250.0, 10.0);
            std::printf ("  music: %d attacks with release 50 %%, %d with release 10 %%\n", c.mix, shortRelease.mix);
            check (shortRelease.mix >= 40 && shortRelease.inLfe >= 21 && shortRelease.inLfe <= 25,
                   "music: a short release also finds the hi-hats, still not in the LFE", shortRelease.mix);
            check (c.inLfe >= 21 && c.inLfe <= 25, "music: the kicks, and only them, are in the LFE", c.inLfe);
            check (std::abs (c.median - 12.0) < 0.5 && c.spread < 1.5, "music: LFE offset under a bass line", c.median);
        }
        {
            const auto c = run (scene (true, 0.0, -1.0, 1.0));
            check (std::abs (c.median) < 0.5 && c.inverted * 10 >= c.inLfe * 9, "music: inverted LFE kick seen as aligned and inverted", c.median);
        }
        {
            const auto c = run (scene (true, -0.006, 1.0, 1.0));
            check (std::abs (c.median + 6.0) < 0.5, "music: LFE kick 6 ms early", c.median);
        }
        {
            // A weak hit under a loud bass needs a narrow search: with a wide one, most are lost
            const auto c = run (scene (true, 0.012, 1.0, 0.25), 50.0);
            const auto wide = run (scene (true, 0.012, 1.0, 0.25));
            std::printf ("  music, kick 12 dB lower under the same bass: %d of 24 kicks found in the LFE with a 50 ms search (%d with 250 ms), %+.1f ms\n",
                         c.inLfe, wide.inLfe, c.median);
            check (c.inLfe >= 12 && std::abs (c.median - 12.0) < 1.5, "music: quiet kick under a loud bass line", c.inLfe);
        }
        {
            const auto c = run (scene (false, 0.0, 1.0, 1.0));
            check (c.mix >= 23 && c.inLfe <= 1, "music: LFE with the bass line only shares no attack but its start", c.inLfe);
        }
    }
    {
        // A hit with a long, uneven tail (a kick with a cymbal), the LFE 200 ms
        // late: one attack, read as late. Nothing in the tail may be taken for
        // a new attack to which the same LFE hit would then look "early".
        const auto n = (size_t) (9.0 * sampleRate);
        Scene s;
        s.c.assign (n, 0.0f);
        s.lfe.assign (n, 0.0f);
        std::mt19937 rng (3);
        std::normal_distribution<double> normal (0.0, 1.0);

        for (size_t i = 0; i < n; ++i)
        {
            const double t = (double) i / sampleRate, white = normal (rng);

            for (double t0 = 1.0; t0 < 8.0; t0 += 2.0)
            {
                const double u = t - t0, v = u - 0.200;

                if (u >= 0.0)
                {
                    // thump, then a cymbal whose level wobbles by 6 dB as it rings out
                    const double wobble = 1.0 + 0.5 * std::sin (2.0 * pi * 7.0 * u);
                    s.c[i] += (float) (0.4 * std::sin (2.0 * pi * 90.0 * u) * std::exp (-u / 0.08)
                                         + 0.12 * white * wobble * std::exp (-u / 0.5));
                }

                if (v >= 0.0)
                    s.lfe[i] += (float) (0.3 * std::sin (2.0 * pi * 35.0 * v) * std::exp (-v / 0.25) * (1.0 - std::exp (-v / 0.01)));
            }
        }

        LfeEngine e (sampleRate, 1.0, 0.0);
        const auto data = s.interleaved();
        int total = 0, late = 0, early = 0;

        for (size_t pos = 0; pos < s.length(); pos += blockSize)
        {
            e.push (data.data() + pos * numChannels, (int) std::min ((size_t) blockSize, s.length() - pos));

            for (const auto& ev : e.takeTransientEvents())
            {
                ++total;
                late += ev.inLfe && ev.lfeAttack && std::abs (ev.attackDelayMs - 200.0) < 12.0;
                early += ev.inLfe && ((ev.lfeAttack && ev.attackDelayMs < -10.0) || (ev.match >= 0.3 && ev.delayMs < -10.0));
            }
        }

        std::printf ("  kick with a ringing cymbal, LFE 200 ms late: %d attacks, %d read as late, %d as early\n", total, late, early);
        check (late == 4 && early == 0, "ringing tail: the LFE is late, never early", early);
        check (total <= 5, "ringing tail: not taken for new attacks", total);
    }
    {
        // A send that does not look like its source: kick above 60 Hz in the
        // centre, a 30 Hz thud in the LFE, 200 ms late. The waveforms cannot be
        // matched; the attacks can still be timed.
        const auto n = (size_t) (8.0 * sampleRate);
        Scene s;
        s.c.assign (n, 0.0f);
        s.lfe.assign (n, 0.0f);

        for (size_t i = 0; i < n; ++i)
        {
            const double t = (double) i / sampleRate;

            for (double t0 = 1.0; t0 < 7.0; t0 += 1.5)
            {
                const double u = t - t0, v = u - 0.200;

                if (u >= 0.0)
                    s.c[i] += (float) (0.4 * std::sin (2.0 * pi * 95.0 * u) * std::exp (-u / 0.06) * (1.0 - std::exp (-u / 0.001)));

                if (v >= 0.0)
                    s.lfe[i] += (float) (0.3 * std::sin (2.0 * pi * 30.0 * v) * std::exp (-v / 0.2) * (1.0 - std::exp (-v / 0.01)));
            }
        }

        for (double range : { 250.0, 50.0 })
        {
            LfeEngine e (sampleRate, 1.0, 0.0);
            TransientSettings tuning;
            tuning.searchMs = range;
            e.setTransientSettings (tuning);
            const auto data = s.interleaved();
            int timed = 0, total = 0;
            double worst = 0.0, likeness = 0.0;

            for (size_t pos = 0; pos < s.length(); pos += blockSize)
            {
                e.push (data.data() + pos * numChannels, (int) std::min ((size_t) blockSize, s.length() - pos));

                for (const auto& ev : e.takeTransientEvents())
                {
                    ++total;

                    if (ev.lfeAttack)
                    {
                        ++timed;
                        worst = std::max (worst, std::abs (ev.attackDelayMs - 200.0));
                        likeness = std::max (likeness, ev.match);
                    }
                }
            }

            if (range > 200.0)
            {
                std::printf ("  unlike LFE send 200 ms late: %d of %d attacks timed, worst error %.0f ms, likeness %.2f\n", timed, total, worst, likeness);
                check (total == 4 && timed == 4 && worst < 12.0, "unlike LFE send, 200 ms late: timed attack against attack", worst);
            }
            else
                check (timed == 0, "LFE attack outside the search range: not paired", timed);
        }
    }
    {
        // Steady low noise, unrelated in the screen and the LFE: hardly any attack
        Scene s;
        s.c = noise (30.0, 51);
        s.lfe = noise (30.0, 52);
        LfeEngine e (sampleRate, 1.0, 0.0);
        const auto data = s.interleaved();
        int attacks = 0;

        for (size_t pos = 0; pos < s.length(); pos += blockSize)
        {
            e.push (data.data() + pos * numChannels, (int) std::min ((size_t) blockSize, s.length() - pos));
            attacks += (int) e.takeTransientEvents().size();
        }

        std::printf ("  steady noise, 30 s: %d attacks reported (its start is one)\n", attacks);
        check (attacks <= 4, "steady noise: no stream of false attacks", attacks);
    }
    {
        // Kick in the screen channel only, unrelated tone in the LFE: nothing to report
        Scene s;
        s.c = kicks (6.0, 0.0, 1.0);
        s.lfe = sine (33.0, -14.0, 6.0);
        check (collect (s).empty(), "unrelated LFE: no event", (double) collect (s).size());
    }
    {
        // A steady tone has a single attack: its start
        Scene s;
        s.c = delayed (sine (40.0, -10.0, 6.0), 0.5);
        s.lfe = s.c;
        check (collect (s).size() == 1, "steady tone: only its start counts", (double) collect (s).size());
    }
    {
        // Unrelated noise in both channels: no attack, no event
        Scene s;
        s.c = noise (6.0, 11);
        s.lfe = noise (6.0, 12);
        const auto events = collect (s);
        int strong = 0;

        for (const auto& ev : events)
            strong += ev.match > 0.5;

        check (strong == 0, "steady unrelated noise: nothing above the default threshold", strong);
    }
}

static void testPlaybackChains()
{
    std::printf ("playback systems, robustness, downmix, overlap\n");
    const PlaybackSimulator sim;
    const double asHeard = std::pow (10.0, -10.0 / 20.0);   // LFE recorded 10 dB down plays as loud as a screen channel
    const auto n = noise (10.0, 71);

    const auto cinema = [] (const Translation& t, double delayMs, bool inverted)
    {
        for (const auto& c : t.chains)
            if (c.kind == ChainResult::Kind::cinema && c.delayMs == delayMs && c.inverted == inverted)
                return c;

        return ChainResult();
    };

    const auto home = [] (const Translation& t, double corner, bool encoder)
    {
        for (const auto& c : t.chains)
            if (c.kind == ChainResult::Kind::bassManaged && c.crossoverHz == corner && c.encoderFilter == encoder)
                return c;

        return ChainResult();
    };

    const auto stereo = [] (const Translation& t) { return t.chains.back(); };

    {
        // Screen alone: nothing depends on the subwoofer, every system gives the reference
        LfeEngine e (sampleRate);   // default engine, i.e. with the display trim
        Scene s;
        s.c = n;
        run (e, s);
        const auto t = sim.compute (e.result());
        double worst = 0.0;

        for (const auto& c : t.chains)
            worst = std::max (worst, std::abs (c.changeDb));

        check (t.chains.size() == 17, "17 systems: 10 cinema, 6 bass managed, stereo (no high-passed cinema: not the mix's doing)", (double) t.chains.size());
        check (cinema (t, 0.0, false).weight == 1.0 && cinema (t, 0.0, true).weight == 1.0, "on time counts fully, either polarity", 0.0);
        check (home (t, 80.0, false).weight == 1.0, "bass managed counts fully", home (t, 80.0, false).weight);
        check (worst < 0.05, "screen alone: every system within 0.05 dB of the reference", worst);
        check (t.robustness > 99.9, "screen alone: robustness 100", t.robustness);
        check (t.lfeShare < 0.01, "screen alone: LFE carries nothing", t.lfeShare);

        // Every placement a conforming cinema allows counts fully: the score is the worst case
        check (cinema (t, 2.5, false).weight == 1.0 && cinema (t, -5.0, true).weight == 1.0, "early and late count fully, as on time", 0.0);
        check (std::abs (cinema (t, 2.5, false).weight / cinema (t, -2.5, false).weight - 1.0) < 1e-9, "early and late count alike", 0.0);
    }
    {
        // LFE alone: the cinema systems all agree, a stereo downmix has nothing left
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.lfe = n;
        run (e, s);
        const auto t = sim.compute (e.result());
        check (std::abs (cinema (t, 5.0, true).changeDb) < 0.05, "LFE alone: delay and polarity change nothing", cinema (t, 5.0, true).changeDb);
        check (stereo (t).changeDb < -20.0, "LFE alone: nothing left in stereo", stereo (t).changeDb);
        check (t.lfeShare > 0.99, "LFE alone: it carries all the bass", t.lfeShare);
        // Wide-band bass: the part below 40 Hz counts less and less down to 25 Hz; ceiling 1
        check (t.dependence > 0.90, "LFE alone, 20-120 Hz: near-total dependence", t.dependence);
        check (t.robustness < 10.0, "LFE alone: under 10, the room alone decides the bass", t.robustness);

        double worst = 0.0;

        for (const auto& c : t.chains)
            if (c.kind != ChainResult::Kind::stereo)
                worst = std::max (worst, c.weight * c.penalty);

        check (std::abs (t.interaction - worst) < 1e-12, "interaction = worst relevance x penalty", t.interaction);

        // All the bass in the LFE: it follows the subwoofer level exactly, which is expected
        check (t.levelDependence < 0.02, "LFE alone: no level dependence, the bass moves as expected", t.levelDependence);
        check (std::abs (t.robustness - 100.0 * (1.0 - t.interaction) * (1.0 - t.dependence) * (1.0 - 0.15 * t.levelDependence)) < 1e-9,
               "robustness = 100 (1 - interaction) (1 - dependence) (1 - 0.15 level dependence)", t.robustness);
        std::printf ("  LFE alone: robustness %.0f\n", t.robustness);
    }
    {
        // Unrelated signals, the LFE as loud as the screen channel when heard.
        // The simulator reads the last 0.2 s or so: two noises of equal long-term
        // level differ by up to about 1 dB over that span, hence the tolerances.
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = scaled (noise (10.0, 72), asHeard);
        run (e, s);
        const auto t = sim.compute (e.result());
        check (std::abs (t.lfeBalanceDb) < 1.2, "equal levels: balance 0 dB", t.lfeBalanceDb);
        // Unrelated: only what chance coincidences over the window do (measured, not taken out)
        check (std::abs (cinema (t, 5.0, true).changeDb) < 0.5, "unrelated: delay and polarity change no more than chance does (0.5 dB)",
               cinema (t, 5.0, true).changeDb);
        check (std::abs (stereo (t).changeDb + 3.01) < 0.8, "half the bass in the LFE: stereo loses about 3 dB", stereo (t).changeDb);
        check (std::abs (home (t, 80.0, false).changeDb) < 1.0, "unrelated: bass management stays close", home (t, 80.0, false).changeDb);
        std::printf ("  unrelated, equal levels: robustness %.0f, level dependence %.2f (%+.1f dB)\n", t.robustness, t.levelDependence, t.levelDeviationDb);
        check (t.levelDependence < 0.15, "unrelated LFE: the bass follows the subwoofer level as expected", t.levelDependence);
    }
    {
        // The case to avoid: unrelated, but the LFE 6 dB above the screen channel
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = scaled (noise (10.0, 73), 2.0 * asHeard);
        run (e, s);
        const auto t = sim.compute (e.result());
        check (std::abs (t.lfeBalanceDb - 6.02) < 1.2, "LFE 6 dB above the screen", t.lfeBalanceDb);
        check (std::abs (stereo (t).changeDb + 6.99) < 1.0, "LFE 6 dB up: stereo loses about 7 dB", stereo (t).changeDb);
        std::printf ("  unrelated, LFE 6 dB above: robustness %.0f\n", t.robustness);
    }
    {
        // Same signal in L and (as heard) in the LFE
        LfeEngine e (sampleRate);
        Scene s;
        s.l = n;
        s.lfe = scaled (n, asHeard);
        run (e, s);
        const auto t = sim.compute (e.result());
        check (cinema (t, 0.0, true).changeDb < -10.0, "identical: an inverted subwoofer cancels", cinema (t, 0.0, true).changeDb);
        check (cinema (t, 0.0, true).penalty > 0.99, "identical: that system gets the full penalty", cinema (t, 0.0, true).penalty);
        check (std::abs (stereo (t).changeDb + 6.02) < 0.5, "identical: stereo loses 6 dB", stereo (t).changeDb);
        check (t.overlap[1].amount > 0.9 && t.overlap[2].amount > 0.9, "equal levels: full overlap", t.overlap[1].amount);
        check (t.robustness < 1.0, "identical: 0, an inverted subwoofer cancels the bass", t.robustness);
        check (t.worstChain >= 0 && t.chains[(size_t) t.worstChain].inverted, "identical: the worst system has the subwoofer inverted",
               (double) t.worstChain);
        std::printf ("  identical signals: robustness %.0f, level dependence %.2f (%+.1f dB)\n", t.robustness, t.levelDependence, t.levelDeviationDb);
        check (t.levelDependence > 0.5 && t.levelMeanDb > 1.5 && std::abs (t.levelDeviationDb) > 20.0,
               "identical signals: a subwoofer level error swings the bass far beyond what is expected", t.levelMeanDb);

        // Taken as recorded (no +10 dB), the LFE is 10 dB under the screen: an inverted subwoofer
        // no longer cancels the bass; against the subwoofer in polarity it is 5.7 dB down
        // (20 log ((1 - 0.316) / (1 + 0.316))). Still heard: near the threshold loudness grows
        // fast (ISO 532-1), so the score stays low on this quiet noise.
        const auto asRecorded = sim.compute (e.result(), PlaybackSimulator::Level::strong, 0.0);
        check (asRecorded.lfeBalanceDb < -9.0 && asRecorded.lfeBalanceDb > -11.0, "LFE gain 0 dB: the LFE is weighed as recorded", asRecorded.lfeBalanceDb);
        check (cinema (asRecorded, 0.0, true).changeDb > -6.5 && cinema (asRecorded, 0.0, true).changeDb < -5.0
                   && asRecorded.robustness >= t.robustness,
               "LFE gain 0 dB: the inverted subwoofer is 5.7 dB down instead of cancelling", cinema (asRecorded, 0.0, true).changeDb);

        // The choices are adjustable
        PlaybackSimulator tuned;
        tuned.tuning.toleranceDb = { { 3.0, 2.0, 4.0 } };
        tuned.tuning.levelDependenceWeight = 0.0;
        check (tuned.compute (e.result(), PlaybackSimulator::Level::strong, 0.0).robustness > asRecorded.robustness,
               "tuning: a wider tolerance raises the score", tuned.compute (e.result(), PlaybackSimulator::Level::strong, 0.0).robustness);
    }
    {
        // LFE 5 ms late in the mix: a subwoofer 5 ms early realigns it. Against the
        // reference (the mix as it is, average cosine -0.374 over the band) that is +5.0 dB.
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = delayed (scaled (n, asHeard), 0.005);
        run (e, s);
        const auto t = sim.compute (e.result());
        check (std::abs (cinema (t, -5.0, false).changeDb - 5.04) < 0.6, "late LFE realigned by the system: +5.0 dB",
               cinema (t, -5.0, false).changeDb);
        check (std::abs (cinema (t, 0.0, false).changeDb) < 1e-9, "the reference itself reads 0 dB", cinema (t, 0.0, false).changeDb);
        std::printf ("  LFE 5 ms late: robustness %.0f\n", t.robustness);

        // One band, one system, checked by hand: a level difference d in a band
        // costs (|d| - 1) / (D - 1), D being the dB that double loudness there
        const auto& c = cinema (t, -5.0, false);
        double expected = 0.0, total = 0.0;
        (void) total;

        for (int b = 0; b < 4; ++b)
            expected = std::max (expected, std::clamp ((std::abs (c.bandChangeDb[(size_t) b]) - 1.0)
                                                         / (PlaybackSimulator::doublingDb[b] - 1.0), 0.0, 1.0));

        check (c.penalty <= expected + 1e-9, "a system's penalty never exceeds its worst band", c.penalty);
    }
    {
        // Detectability (Free TV OP-60, ISO 226): a tone heard only in the LFE disappears in the
        // downmix: the dependence is the share of listeners who lose it, whatever its frequency
        for (double hz : { 20.0, 30.0, 40.0, 50.0, 70.0, 100.0 })
        {
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene s;
            s.lfe = sine (hz, -20.0, 5.0);
            run (e, s);
            const auto t = sim.compute (e.result());
            check (t.dependence > 0.95, "a tone heard only in the LFE is lost without it: full dependence", t.dependence);
            std::printf ("  LFE alone, %3.0f Hz tone: dependence %.2f, robustness %.0f\n", hz, t.dependence, t.robustness);
        }

        // The same 20 Hz tone 40 dB lower is under the threshold (78 dB SPL at 20 Hz): nothing heard, nothing lost
        {
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene s;
            s.lfe = sine (20.0, -60.0, 5.0);
            run (e, s);
            const auto t = sim.compute (e.result());
            check (t.dependence < 1e-9, "an LFE tone nobody hears costs no dependence", t.dependence);
        }

        // A gunshot mixed with its boom only in the LFE, the screen carrying only highs (2 kHz): the boom
        // is heard, and the downmix without LFE has no bass left: it fails, even quiet
        for (double lfeDb : { -30.0, -60.0 })
        {
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene s;
            s.c = sine (2000.0, -12.0, 8.0);
            auto boom = noise (8.0, 9);
            double a = 0.0, b = 0.0, hp = 0.0, rms = 0.0;
            const double lo = 1.0 - std::exp (-2.0 * pi * 90.0 / sampleRate), hi = 1.0 - std::exp (-2.0 * pi * 25.0 / sampleRate);

            for (auto& v : boom)
            {
                a += lo * (v - a); b += lo * (a - b); hp += hi * (b - hp);
                v = (float) (b - hp);
                rms += v * v;
            }

            s.lfe = scaled (boom, std::pow (10.0, lfeDb / 20.0) / std::sqrt (rms / (double) boom.size()));
            run (e, s);
            const auto t = sim.compute (e.result(), PlaybackSimulator::Level::medium);
            std::printf ("  boom only in the LFE at %.0f dBFS, screen 2 kHz only: dependence %.2f, score %.0f\n", lfeDb, t.dependence, t.robustness);
            check (t.dependence > 0.8 && t.robustness < 20.0, "a boom only in the LFE, highs only on the screen: lost in the downmix, the score falls", t.robustness);
        }

        // An unrelated LFE 6 dB above the screen: a sound of its own, heard over the screen, that only
        // the LFE carries (the LFE is support or effect, nothing of its own: lost in the downmix)
        {
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene s;
            s.c = noise (8.0, 41);
            s.lfe = scaled (noise (8.0, 42), std::pow (10.0, (6.0 - 10.0) / 20.0));
            run (e, s);
            const auto t = sim.compute (e.result());
            check (t.dependence > 0.8 && t.downmixChangeDb < -5.0,
                   "an unrelated LFE 6 dB above the screen: content heard only in the LFE, lost in the downmix", t.dependence);
        }

        // Audibility point by point: two tones in the same rating band (30-60 Hz), at the same
        // level near threshold, are not heard alike: the threshold is about 15 dB higher at 33 Hz
        {
            double heard[2];
            int i = 0;

            for (double hz : { 33.0, 57.0 })
            {
                LfeEngine e (sampleRate, 1.0, 0.0);
                Scene s;
                s.c = sine (hz, -55.0, 5.0);
                run (e, s);
                heard[i++] = sim.compute (e.result()).bandAudible[1];
            }

            std::printf ("  tone at -55 dBFS, 85 dB(C): heard by %.0f %% at 33 Hz, %.0f %% at 57 Hz (same band)\n", 100.0 * heard[0], 100.0 * heard[1]);
            check (heard[1] > heard[0] + 0.2, "audibility follows the threshold inside a band, not only at its centre", heard[1] - heard[0]);
        }

        // The cancellation risk is unchanged: a 20 Hz tone copied into the centre still scores 0
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.c = sine (25.0, -20.0, 5.0);
        s.lfe = scaled (s.c, asHeard);
        run (e, s);
        check (sim.compute (e.result()).robustness < 1.0, "infra-bass shared with the screen still cancels with an inverted sub",
               sim.compute (e.result()).robustness);
    }
    {
        // The three levels on the same mix (LFE 10 dB below the screen, 60 % copied
        // from it): Soft is the most lenient, Strong the strictest; the anchors hold.
        const auto other = noise (10.0, 76);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = scaled (sum (scaled (n, 0.6), scaled (other, 0.8)), 0.316 * asHeard);
        run (e, s);
        using Level = PlaybackSimulator::Level;
        const double soft = sim.compute (e.result(), Level::soft).robustness;
        const double medium = sim.compute (e.result(), Level::medium).robustness;
        const double strong = sim.compute (e.result(), Level::strong).robustness;
        check (soft >= medium && medium >= strong, "Soft >= Medium >= Strong", soft - strong);
        check (soft > medium, "Soft is more lenient than Medium on the same mix", soft - medium);
        check (strong < medium - 2.0, "Strong is clearly stricter than Medium", medium - strong);
        std::printf ("  LFE 10 dB below, 60 %% shared: Soft %.0f, Medium %.0f, Strong %.0f\n", soft, medium, strong);

        LfeEngine same (sampleRate, 1.0, 0.0);
        Scene copy;
        copy.l = n;
        copy.lfe = scaled (n, asHeard);
        run (same, copy);
        check (sim.compute (same.result(), Level::soft).robustness < 1.0, "identical LFE scores 0 even at Soft",
               sim.compute (same.result(), Level::soft).robustness);
        check (PlaybackSimulator::alertThreshold (Level::soft) == 0.90 && PlaybackSimulator::alertThreshold (Level::medium) == 0.75
                 && PlaybackSimulator::alertThreshold (Level::strong) == 0.50, "alert thresholds 0.90 / 0.75 / 0.50", 0.0);
    }
    {
        // Between the anchors: an LFE that only partly copies the screen, 10 dB
        // below it when heard (so that dependence stays out of the way)
        const auto other = noise (10.0, 74);
        double previous = 101.0;

        for (double shared : { 0.0, 0.3, 0.6, 1.0 })
        {
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene s;
            s.l = n;
            s.lfe = scaled (sum (scaled (n, shared), scaled (other, std::sqrt (1.0 - shared * shared))), 0.316 * asHeard);
            run (e, s);
            const auto t = sim.compute (e.result());
            check (t.robustness <= previous + 1.0, "the more the LFE copies the screen, the lower the score", t.robustness);
            previous = t.robustness;
            std::printf ("  LFE 10 dB below the screen, %.0f %% shared: robustness %.0f, level dependence %.2f (%+.1f dB)\n",
                         100.0 * shared, t.robustness, t.levelDependence, t.levelDeviationDb);
        }
    }
    {
        // ISO 226:2003. Known points of the standard: the threshold-side values
        // quoted in the documentation, the round trip, and the dB that double
        // loudness around 80 phon.
        check (std::abs (PlaybackSimulator::iso226Phon (40.0, PlaybackSimulator::iso226Spl (40.0, 63.0)) - 63.0) < 1e-6, "ISO 226: SPL -> phon -> SPL", 0.0);
        check (std::abs (PlaybackSimulator::iso226Spl (25.0, 90.0) - PlaybackSimulator::iso226Spl (25.0, 80.0) - 5.0) < 0.1
                 && std::abs (PlaybackSimulator::iso226Spl (100.0, 90.0) - PlaybackSimulator::iso226Spl (100.0, 80.0) - 6.9) < 0.1,
               "ISO 226: 5.0 dB double loudness at 25 Hz, 6.9 dB at 100 Hz, around 80 phon",
               PlaybackSimulator::iso226Spl (25.0, 90.0) - PlaybackSimulator::iso226Spl (25.0, 80.0));
        check (PlaybackSimulator::iso226Spl (25.0, 60.0) > PlaybackSimulator::iso226Spl (100.0, 60.0) + 15.0,
               "ISO 226: a low tone needs far more level for the same loudness",
               PlaybackSimulator::iso226Spl (25.0, 60.0) - PlaybackSimulator::iso226Spl (100.0, 60.0));

        // ISO 532-1: from 40 phon a doubling of loudness is 10 phon; below, loudness grows
        // faster, so fewer dB double it (25 Hz: 5.0 dB at 60 phon, 3.2 dB at 20 phon)
        {
            const double at60 = PlaybackSimulator::loudnessDoublingDb (25.0, 60.0);
            const double tenPhon = PlaybackSimulator::iso226Spl (25.0, 70.0) - PlaybackSimulator::iso226Spl (25.0, 60.0);
            const double at20 = PlaybackSimulator::loudnessDoublingDb (25.0, 20.0), at10 = PlaybackSimulator::loudnessDoublingDb (25.0, 10.0);
            std::printf ("  dB doubling the loudness at 25 Hz: %.2f at 60 phon, %.2f at 20 phon, %.2f at 10 phon\n", at60, at20, at10);
            check (std::abs (at60 - tenPhon) < 1e-9 && std::abs (at20 - 3.22) < 0.05 && at10 < at20 && at20 < at60,
                   "ISO 532-1: 10 phon per doubling from 40 phon, fewer dB near the threshold", at20);
        }

        // A 50 Hz tone peaking at -20 dBFS in the centre, i.e. -23 dBFS RMS: 3 dB under
        // the calibration level, 82 dB SPL at the cinema calibration
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.c = sine (50.0, -20.0, 6.0);
        run (e, s);
        PlaybackSimulator loud, quiet;
        quiet.tuning.listeningLevelDbC = 76.0;
        const auto a85 = loud.compute (e.result()), a76 = quiet.compute (e.result());
        std::printf ("  50 Hz at -23 dBFS RMS: %.1f dB SPL and %.0f phon at 85 dB(C); %.1f dB SPL and %.0f phon at 76 dB(C)\n",
                     a85.bandSplDb[1], a85.bandPhon[1], a76.bandSplDb[1], a76.bandPhon[1]);
        check (std::abs (a85.bandSplDb[1] - 82.0) < 0.3, "listening level: a tone 3 dB under the calibration signal reads 3 dB under the level", a85.bandSplDb[1]);
        check (std::abs (a85.bandSplDb[1] - a76.bandSplDb[1] - 9.0) < 0.01 && a85.bandPhon[1] > a76.bandPhon[1] + 10.0,
               "listening level: 9 dB lower is heard much quieter in the bass", a85.bandPhon[1] - a76.bandPhon[1]);
    }
    {
        // ISO 226:2023: at the threshold a tone is at 2.4 phon (the 1 kHz threshold), and Table 1 gives back itself
        check (std::abs (PlaybackSimulator::iso226Phon (40.0, 51.1) - 2.4) < 1e-9 && std::abs (PlaybackSimulator::iso226Spl (63.0, 2.4) - 37.5) < 1e-9,
               "ISO 226:2023: the threshold of hearing is 2.4 phon at every frequency", PlaybackSimulator::iso226Phon (40.0, 51.1));
        check (std::abs (PlaybackSimulator::iso226Phon (50.0, PlaybackSimulator::iso226Spl (50.0, 60.0)) - 60.0) < 1e-9,
               "ISO 226:2023: Formula (2) is the inverse of Formula (1)", PlaybackSimulator::iso226Phon (50.0, PlaybackSimulator::iso226Spl (50.0, 60.0)));

        // Audibility (ISO 226:2023 threshold, as ISO 389-7:2019; listeners spread by 5 dB)
        check (std::abs (PlaybackSimulator::hearingThresholdDb (20.0) - 78.1) < 1e-9
                 && std::abs (PlaybackSimulator::hearingThresholdDb (63.0) - 37.5) < 1e-9, "threshold of hearing: ISO 226 values", 0.0);
        check (std::abs (PlaybackSimulator::audibleShare (40.0, PlaybackSimulator::hearingThresholdDb (40.0), 5.0) - 0.5) < 1e-9,
               "at the threshold, half the listeners hear it", 0.0);
        check (PlaybackSimulator::audibleShare (40.0, PlaybackSimulator::hearingThresholdDb (40.0) + 10.0, 5.0) > 0.97
                 && PlaybackSimulator::audibleShare (40.0, PlaybackSimulator::hearingThresholdDb (40.0) - 10.0, 5.0) < 0.03,
               "two sigma above: nearly all hear it; two below: nearly none", 0.0);

        // The same LFE-identical-to-screen mix, played loud and played very quietly
        const auto identical = [] (double gain)
        {
            const auto bass = scaled (noise (8.0, 95), gain);
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene s;
            s.c = bass;
            s.lfe = scaled (bass, std::pow (10.0, -10.0 / 20.0));
            run (e, s);
            return e.result();
        };

        PlaybackSimulator sim, off, quietRoom;
        off.tuning.audibility = false;
        off.tuning.moore = false;           // the band model: with audibility off, level does not matter (the ear's loudness always depends on it)
        quietRoom.tuning.listeningLevelDbC = 70.0;
        const auto loud = identical (1.0), faint = identical (0.0005);     // white noise at -20 and at -86 dBFS
        const double loudScore = sim.compute (loud).robustness, faintScore = sim.compute (faint).robustness;
        std::printf ("  identical LFE: robustness %.0f at -20 dBFS, %.0f at -86 dBFS (inaudible at 85 dB(C)), %.0f with audibility off\n",
                     loudScore, faintScore, off.compute (faint).robustness);
        check (loudScore < 1.0, "identical LFE, audible: 0", loudScore);
        check (faintScore > 99.0, "identical LFE, under the threshold of hearing: nothing heard changes, 100", faintScore);
        check (off.compute (faint).robustness < 1.0, "audibility off: level does not matter", off.compute (faint).robustness);

        // A level that a quieter room no longer hears
        const auto middle = identical (0.02);      // -54 dBFS
        std::printf ("  identical LFE at -54 dBFS: robustness %.0f at 85 dB(C), %.0f at 70 dB(C)\n",
                     sim.compute (middle).robustness, quietRoom.compute (middle).robustness);
        check (quietRoom.compute (middle).robustness > sim.compute (middle).robustness + 20.0,
               "a quieter listening level hears less of the bass", quietRoom.compute (middle).robustness);

        // LFE level dependence: every cinema and bass-managed system, at every subwoofer level
        check (sim.compute (loud).levelScenarios == 16 * PlaybackSimulator::numLevelSteps,
               "level dependence rated for each of the 16 cinema and home systems at each subwoofer level", sim.compute (loud).levelScenarios);
    }
    {
        // The bass in L and R, a quieter centre, and an LFE that is the centre
        // inverted: against the centre alone it cancels, against the whole
        // screen it is small. Correlation says -1; the level-weighted value
        // says how little it matters.
        const auto bass = noise (8.0, 91);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = bass;
        s.r = bass;
        s.c = scaled (bass, 0.4);
        s.lfe = scaled (bass, -0.4);
        run (e, s);
        const auto& a = e.result();
        std::printf ("  LFE = inverted centre under a louder L and R: correlation %.2f, level-weighted %.2f\n",
                     over (a, a.correlation[chC], 30.0, 100.0).hi, over (a, a.interaction[chC], 30.0, 100.0).lo);
        check (over (a, a.correlation[chC], 30.0, 100.0).hi < -0.95, "small opposed LFE: correlation with the centre is -1", over (a, a.correlation[chC], 30.0, 100.0).hi);
        check (over (a, a.interaction[chC], 30.0, 100.0).lo > -0.12, "small opposed LFE: weighed against the whole screen, it counts little",
               over (a, a.interaction[chC], 30.0, 100.0).lo);
    }
    {
        // The same bass in L, C and R, and an unrelated LFE 9 dB below the screen:
        // the LFE carries about a tenth of the bass, and leaving it out costs
        // half a dB. How L, C and R fold into two channels is not its doing.
        const auto bass = noise (10.0, 81);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = bass;
        s.c = bass;
        s.r = bass;
        s.lfe = scaled (noise (10.0, 82), 3.0 * 0.35 * asHeard);
        run (e, s);
        const auto t = sim.compute (e.result());
        std::printf ("  same bass in L, C, R; LFE %+.1f dB against the screen, %.0f %% of the bass: dependence %.2f, robustness %.0f\n",
                     t.lfeBalanceDb, 100.0 * t.lfeShare, t.dependence, t.robustness);
        check (t.lfeShare > 0.07 && t.lfeShare < 0.16, "small LFE under a screen sharing its bass: about a tenth of the bass", t.lfeShare);
        check (t.dependence < 0.25, "small LFE: the downmix without it stays within half the tolerance (ST 202, as the ear hears it)", t.dependence);
        check (std::abs (t.downmixChangeDb) < 0.8, "small LFE: the bass without it is within 0.8 dB", t.downmixChangeDb);
        check (t.robustness >= 75.0, "small unrelated LFE: within 1 dB everywhere (75 or more: no orange)", t.robustness);
    }

    {
        // Equal levels, partly shared
        const auto other = noise (10.0, 75);

        for (double shared : { 0.3, 0.6 })
        {
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene s;
            s.l = n;
            s.lfe = scaled (sum (scaled (n, shared), scaled (other, std::sqrt (1.0 - shared * shared))), asHeard);
            run (e, s);
            const auto loud = sim.compute (e.result());
            std::printf ("  LFE as loud as the screen, %.0f %% shared: robustness %.0f, level dependence %.2f (%+.1f dB)\n",
                         100.0 * shared, loud.robustness, loud.levelDependence, loud.levelDeviationDb);
        }
    }
    {
        // Band levels: a -20 dBFS sine at 75 Hz is -23 dBFS RMS in the 60-90 Hz band
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = sine (75.0, -20.0, 6.0);
        s.lfe = sine (40.0, -40.0, 6.0);
        run (e, s);
        const auto t = sim.compute (e.result());
        check (std::abs (t.overlap[1].screenDb + 23.0) < 1.0, "band RMS level of a sine", t.overlap[1].screenDb);
        check (std::abs (t.overlap[0].lfeDb + 33.0) < 1.0, "LFE band level includes its +10 dB", t.overlap[0].lfeDb);
        check (t.overlap[1].amount < 0.01, "no overlap when only one of them plays in the band", t.overlap[1].amount);
    }
    {
        // Whole-session polarity
        LfeEngine opposed (sampleRate, 1.0, 0.0);
        Scene c;
        c.l = n;
        c.lfe = scaled (n, -0.2);
        run (opposed, c);
        check (opposed.globalCorrelation (chL) < -0.95, "session polarity: opposed LFE reads -1", opposed.globalCorrelation (chL));
        check (std::abs (opposed.globalSeconds() - 10.0) < 0.5, "session time", opposed.globalSeconds());
        opposed.resetGlobal();
        check (opposed.globalSeconds() == 0.0, "session reset", opposed.globalSeconds());
    }
}

static void testInertiaAndAutoReset()
{
    std::printf ("display inertia, automatic reset\n");
    const double frame = 1.0 / 60.0;

    {
        // A value that flickers between 0.1 and 0.9 ten times a second: the read-out settles near 0.5
        Inertia shown;
        double lo = 1e9, hi = -1e9;

        for (int i = 0; i < 600; ++i)
        {
            const double v = shown.update ((i / 6) % 2 == 0 ? 0.1 : 0.9, frame);

            if (i >= 360)
            {
                lo = std::min (lo, v);
                hi = std::max (hi, v);
            }
        }

        check (lo > 0.40 && hi < 0.60, "flicker 0.1 / 0.9: read-out stays near the middle", hi - lo);
        check (hi - lo < 0.08, "flicker 0.1 / 0.9: read-out barely moves", hi - lo);
        std::printf ("  flicker between 0.1 and 0.9: read-out moves by %.3f\n", hi - lo);
    }
    {
        // A real change from 1 to 2: followed quickly
        Inertia shown;

        for (int i = 0; i < 120; ++i)
            shown.update (1.0, frame);

        check (std::abs (shown.value() - 1.0) < 1e-12, "steady input: read-out equals it", shown.value());
        int frames = 0;

        while (shown.update (2.0, frame) < 1.9 && frames < 600)
            ++frames;

        check (frames * frame < 0.8, "step from 1 to 2: 90 % of the way in under 0.8 s", frames * frame);
        std::printf ("  step from 1 to 2: 90 %% reached after %.2f s\n", frames * frame);
    }
    {
        // Slow drift on top of flicker: the read-out follows the drift, not the flicker
        Inertia shown;
        double worst = 0.0;

        for (int i = 0; i < 1200; ++i)
        {
            const double trend = i * frame * 0.05;      // +0.05 per second
            const double v = shown.update (trend + ((i / 3) % 2 == 0 ? -0.3 : 0.3), frame);

            if (i > 300)
                worst = std::max (worst, std::abs (v - trend));
        }

        check (worst < 0.12, "drift under flicker: read-out stays on the drift", worst);
    }
    {
        // The LFE stops: what was measured against it is cleared by itself
        const auto n = noise (9.0, 81);
        Scene s;
        s.l = n;
        s.lfe = Signal (n.begin(), n.begin() + 4 * sampleRate);     // LFE present for 4 s only

        LfeEngine e (sampleRate, 1.0, 0.0);
        const auto data = s.interleaved();
        int resets = 0;
        double before = 0.0, after = 1.0, resetAt = -1.0;

        for (size_t pos = 0; pos + 800 <= s.length(); pos += 800)
        {
            e.push (data.data() + pos * numChannels, 800);
            e.analyze ({});
            const double t = (double) pos / sampleRate;

            if (e.takeAutoReset())
            {
                ++resets;
                resetAt = t;
            }

            const double c = over (e.result(), e.result().correlation[chL]).mean;

            if (t > 3.0 && t < 3.9)
                before = c;

            if (t > 7.5)
                after = std::abs (c);
        }

        check (before > 0.95, "while the LFE plays: correlation +1", before);
        check (resets == 1, "the LFE goes silent: one automatic reset", resets);
        check (resetAt > 4.0 && resetAt < 6.5, "reset within about 2 s of the LFE stopping", resetAt - 4.0);
        check (after < 0.02, "after the reset: nothing left on the correlation curve", after);
        check (e.lfeLevelDb() < -100.0, "LFE level reads as silent", e.lfeLevelDb());
        std::printf ("  automatic reset %.1f s after the LFE stopped\n", resetAt - 4.0);
    }
    {
        // A short LFE passage followed by digital silence: the engine resets, the
        // alert on screen is held for a moment, then fades (it is not wiped)
        const auto n = noise (8.0, 83);
        Scene s;
        s.l = n;
        s.lfe = Signal (n.begin(), n.begin() + sampleRate);      // 1 s of LFE, then silence
        LfeEngine e (sampleRate, 1.0, 0.0);
        AlertTracker tracker;
        AlertTracker::Options o;
        const auto data = s.interleaved();
        double resetAt = -1.0, peak = 0.0, heldAfter = 0.0, late = 1.0;
        const double frame = 800.0 / sampleRate;

        for (size_t pos = 0; pos + 800 <= s.length(); pos += 800)
        {
            e.push (data.data() + pos * numChannels, 800);
            e.analyze ({});
            const double t = (double) pos / sampleRate;

            if (e.takeAutoReset())
                resetAt = t;

            tracker.update (e.result(), o, frame);
            peak = std::max (peak, tracker.speakerLevel[0]);

            if (resetAt > 0.0 && t > resetAt + 0.8 && t < resetAt + 1.0)
                heldAfter = tracker.speakerLevel[0];

            if (resetAt > 0.0 && t > resetAt + 4.5)
                late = tracker.speakerLevel[0];
        }

        std::printf ("  short LFE then silence: alert %.2f at its peak, %.2f 0.9 s after the reset, %.2f 4.5 s after\n", peak, heldAfter, late);
        check (resetAt > 0.0 && peak > 0.9 && heldAfter > 0.5 * peak, "after the automatic reset the alert stays readable for a moment", heldAfter);
        check (late < 0.1, "then it fades", late);
    }
    {
        // A very quiet LFE (-80 dBFS) is not silence: no reset
        const auto n = noise (6.0, 82);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = n;
        s.lfe = scaled (n, 0.001);
        int resets = 0;
        run (e, s, {}, [&] (double) { resets += e.takeAutoReset(); });
        check (resets == 0, "LFE at -80 dBFS: still analysed, no reset", resets);
        check (over (e.result(), e.result().correlation[chL]).lo > 0.95, "LFE at -80 dBFS: correlation +1", 0.0);
    }
}

static void testRunner()
{
    std::printf ("analysis at the pace of the audio (20 ms steps)\n");

    // Kicks in C, the same 12 ms late in the LFE, over a bed of noise
    Scene s;
    s.c = sum (noise (6.0, 61), sine (45.0, -12.0, 6.0));
    s.lfe = sum (scaled (noise (6.0, 61), 0.5), noise (6.0, 62));
    const auto data = s.interleaved();
    const int frames = (int) s.length();

    struct Result { Snapshot last; long long steps = 0; int reads = 0; };

    // Feed in blocks of `block` frames and read every `readEvery` frames, as a display would
    const auto runWith = [&] (int block, int readEvery)
    {
        AnalysisRunner runner (sampleRate, 1.0);
        Result r;
        int sinceRead = 0;

        for (int pos = 0; pos < frames; pos += block)
        {
            const int n = std::min (block, frames - pos);
            runner.feed (data.data() + (size_t) pos * numChannels, n);
            sinceRead += n;

            if (sinceRead >= readEvery)
            {
                sinceRead = 0;
                Snapshot snap;

                if (runner.take (snap))
                {
                    ++r.reads;
                    r.last = snap;
                }
            }
        }

        Snapshot snap;

        if (runner.take (snap))
            r.last = snap;

        r.steps = r.last.step;
        return r;
    };

    const auto a = runWith (1, 800), b = runWith (517, 800), c = runWith (4096, 96000);

    const long long expected = frames / (int) std::lround (AnalysisRunner::hopSeconds * sampleRate);
    check (a.steps == expected && b.steps == expected && c.steps == expected, "one analysis every 20 ms of audio, whatever the blocks",
           (double) c.steps);

    double worst = 0.0;

    for (size_t i = 0; i < a.last.analysis.facadeDb.size(); ++i)
        worst = std::max ({ worst, std::abs (a.last.analysis.facadeDb[i] - b.last.analysis.facadeDb[i]),
                            std::abs (a.last.analysis.facadeDb[i] - c.last.analysis.facadeDb[i]) });

    for (size_t g = 0; g < a.last.analysis.grid.size(); ++g)
        worst = std::max ({ worst, std::abs (a.last.analysis.correlation[chC][g] - b.last.analysis.correlation[chC][g]),
                            std::abs (a.last.analysis.correlation[chC][g] - c.last.analysis.correlation[chC][g]) });

    check (worst < 1e-9, "same result whatever the block size and however often it is read", worst);

    // A display that stops looking for 2 s loses nothing: the next read sees it all
    check (c.reads >= 1 && c.steps == expected, "a stalled reader misses no step", (double) c.reads);

    // Peaks accumulate between reads
    {
        AnalysisRunner runner (sampleRate, 1.0);
        std::vector<float> click (4 * 2000, 0.0f);
        click[(size_t) 1000 * 4 + chC] = 0.5f;
        runner.feed (click.data(), 2000);
        Snapshot snap;
        check (runner.take (snap) && std::abs (snap.screenPeak[1] - 0.5) < 1e-9, "a peak between two reads is kept", snap.screenPeak[1]);
        check (! runner.take (snap), "nothing new: nothing to read", 0.0);
    }
}

static void testRooms()
{
    std::printf ("room simulation (modal sum, fifteen rooms)\n");

    // The first axial mode of a 10 m long room sits at c / 2L = 17.15 Hz
    {
        const RoomSpec room { "test", "test", 10.0, 6.0, 4.0, 0.5 };
        const std::array<double, 3> front { { 0.1, 3.0, 2.0 } }, back { { 9.9, 3.0, 2.0 } };
        const auto peakBetween = [&] (double lo, double hi)
        {
            double best = lo, value = 0.0;

            for (double f = lo; f <= hi; f += 0.05)
                if (std::abs (RoomSimulator::response (room, front, back, f)) > value)
                {
                    value = std::abs (RoomSimulator::response (room, front, back, f));
                    best = f;
                }

            return best;
        };

        check (std::abs (peakBetween (13.0, 22.0) - RoomSimulator::speedOfSound / 20.0) < 0.5, "first axial mode at c / 2L = 17.15 Hz", peakBetween (13.0, 22.0));
        check (std::abs (peakBetween (30.0, 37.0) - RoomSimulator::speedOfSound / 10.0) < 0.6, "second axial mode at c / L = 34.3 Hz", peakBetween (30.0, 37.0));
    }

    const auto scene = [] (double shared)
    {
        const auto n = noise (8.0, 101), other = noise (8.0, 102);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.c = n;
        s.lfe = scaled (sum (scaled (n, shared), scaled (other, std::sqrt (1.0 - shared * shared))), std::pow (10.0, -10.0 / 20.0));
        run (e, s);
        return e.result();
    };

    PlaybackSimulator sim;
    RoomSimulator rooms;

    // The fifteen cinema rooms only (the rows of the other systems follow them)
    const auto cinemaRooms = [] (RoomSimResult r)
    {
        r.rooms.erase (std::remove_if (r.rooms.begin(), r.rooms.end(), [] (const RoomResult& x) { return x.otherSystem; }), r.rooms.end());
        return r;
    };

    const auto apartAnalysis = scene (0.0), sharedAnalysis = scene (1.0);
    const auto started = std::chrono::steady_clock::now();
    const auto apartAll = rooms.compute (apartAnalysis, sim.compute (apartAnalysis), sim.tuning, PlaybackSimulator::Level::strong, 10.0);
    const auto apart = cinemaRooms (apartAll);
    const double prepareSeconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();
    const auto again = std::chrono::steady_clock::now();
    const auto shared = cinemaRooms (rooms.compute (sharedAnalysis, sim.compute (sharedAnalysis), sim.tuning, PlaybackSimulator::Level::strong, 10.0));
    const double updateMs = 1000.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - again).count();
    std::printf ("  fifteen rooms: prepared in %.2f s, then %.2f ms per update\n", prepareSeconds, updateMs);

    check (apart.rooms.size() == 15 && shared.rooms.size() == 15 && apartAll.rooms.size() == (size_t) RoomSimulator::numRows(),
           "fifteen rooms, then the other systems", (double) apartAll.rooms.size());

    double worstApart = 0.0, lowestApart = 100.0;

    for (const auto& r : apart.rooms)
    {
        lowestApart = std::min (lowestApart, r.roomScore);

        for (double d : r.seatChangeDb)
            worstApart = std::max (worstApart, std::abs (d));
    }

    check (worstApart < 0.5 && lowestApart > 99.0, "decorrelated LFE: the interaction adds nothing at any seat of any room", worstApart);

    for (const auto& r : shared.rooms)
        std::printf ("    %-30s room %5.1f  seats %+5.1f .. %+5.1f dB (median %+5.1f)\n", r.spec.name.c_str(), r.roomScore,
                     *std::min_element (r.seatChangeDb.begin(), r.seatChangeDb.end()), *std::max_element (r.seatChangeDb.begin(), r.seatChangeDb.end()),
                     r.medianDb);

    double meanShared = 0.0;

    for (const auto& r : shared.rooms)
        meanShared += r.roomScore / 15.0;

    int thinner = 0;

    for (const auto& r : shared.rooms)
        thinner += r.medianDb < -0.5;

    // (the seats mostly lose bass: dips, which count less than peaks; 86 instead of under 85 before)
    check (meanShared < 90.0 && thinner >= 12,
           "LFE identical to the screen and as loud: in most rooms the seats lose the in-phase gain heard on the stage", meanShared);
    check (shared.rooms[0].combinedScore <= sim.compute (sharedAnalysis).robustness + 1e-9, "room result = robustness x room score", 0.0);

    // The listening level: the louder, the more of what the rooms do is heard
    {
        const auto quietMix = [] ()
        {
            const auto n = noise (8.0, 103);
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene s;
            s.c = scaled (n, 0.03);
            s.lfe = scaled (n, 0.03 * std::pow (10.0, -10.0 / 20.0));
            run (e, s);
            return e.result();
        }();

        double mean[2] = {};
        int index = 0;

        for (double dbC : { 70.0, 90.0 })
        {
            PlaybackSimulator at;
            at.tuning.listeningLevelDbC = dbC;
            RoomSimulator roomsAt;
            const auto r = cinemaRooms (roomsAt.compute (quietMix, at.compute (quietMix), at.tuning, PlaybackSimulator::Level::strong, 10.0));

            for (const auto& room : r.rooms)
                mean[index] += room.roomScore / (double) r.rooms.size();

            if (r.rooms.empty())
                mean[index] = 100.0;        // nothing heard, nothing in the LFE: nothing to judge, no fault

            ++index;
        }

        std::printf ("  identical LFE at -50 dBFS: mean room score %.0f at 70 dB(C), %.0f at 90 dB(C)\n", mean[0], mean[1]);
        check (mean[1] < mean[0] - 5.0, "a louder listening level makes more of the rooms' faults audible", mean[1]);
    }

    // Bass in opposition of phase between L and R: seen apart, and by the other systems only
    {
        const auto mixOf = [] (double rightSign)
        {
            Signal n, unusedN, c, unusedC;          // bass from 12 to 180 Hz, about -22 dBFS RMS
            quadraturePair (8.0, 104, n, unusedN);
            quadraturePair (8.0, 105, c, unusedC);
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene s;
            s.l = n;
            s.r = scaled (n, rightSign);
            s.c = scaled (c, 0.4);
            run (e, s);
            return e.result();
        };

        const auto inPhase = mixOf (1.0), opposed = mixOf (-1.0);
        const auto tIn = sim.compute (inPhase), tOpp = sim.compute (opposed);
        const char* pairs[] = { "L / R", "L / C", "C / R" };
        std::printf ("  bass of L and R in opposition: %.1f dB at %.0f Hz (%s); in phase: %.1f dB. Stereo PA with subwoofers on L + R: "
                     "%+.1f dB (%.0f) against %+.1f dB (%.0f)\n",
                     tOpp.antiphaseWorstDb, tOpp.antiphaseWorstHz, tOpp.antiphasePair >= 0 ? pairs[tOpp.antiphasePair] : "-", tIn.antiphaseWorstDb,
                     tOpp.others[PlaybackSimulator::stereoPaNoLfe].changeDb, 100.0 * (1.0 - tOpp.others[PlaybackSimulator::stereoPaNoLfe].penalty),
                     tIn.others[PlaybackSimulator::stereoPaNoLfe].changeDb, 100.0 * (1.0 - tIn.others[PlaybackSimulator::stereoPaNoLfe].penalty));
        check (tOpp.antiphaseWorstDb < -10.0 && tOpp.antiphasePair == 0 && tIn.antiphaseWorstDb > -0.5,
               "L and R in opposition: a large loss in any sum, L / R named; in phase: only chance (under 0.5 dB)", tOpp.antiphaseWorstDb);
        check (tOpp.others.size() == (size_t) PlaybackSimulator::numOtherSystems
                 && tOpp.others[PlaybackSimulator::stereoPaNoLfe].penalty > 0.5 && tIn.others[PlaybackSimulator::stereoPaNoLfe].penalty < 0.2,
               "an other system with subwoofers on L + R catches the opposition of phase", tOpp.others[PlaybackSimulator::stereoPaNoLfe].penalty);
    }
}

static void testSignals()
{
    std::printf ("built-in test signals\n");
    const auto& scenes = TestSignals::all();
    std::set<std::string> names;
    int translated = 0;

    for (const auto& scene : scenes)
    {
        names.insert (scene.file);
        translated += ! scene.titleFr.empty() && ! scene.lookForFr.empty() ? 1 : 0;
    }

    check (scenes.size() == 22 && names.size() == scenes.size() && translated == 22,
           "22 test signals, each named once, each with its French text", (double) translated);

    // The same signal twice: the same samples (a file and the app's built-in signal are the same sound)
    double worst = 0.0, energy = 0.0;

    for (const auto& scene : scenes)
    {
        auto a = scene.make(), b = scene.make();

        for (int i = 0; i < 4800; ++i)
        {
            const double t = 0.5 + i / (double) TestSignals::sampleRate;
            const auto x = a (t), y = b (t);
            worst = std::max ({ worst, std::abs (x.l - y.l), std::abs (x.c - y.c), std::abs (x.r - y.r), std::abs (x.lfe - y.lfe) });
            energy += x.l * x.l + x.c * x.c + x.r * x.r + x.lfe * x.lfe;
        }
    }

    check (worst < 1e-12 && energy > 0.0, "each test signal is the same every time it starts", worst);
}

// Timecode labels, LTC read back at every rate, the event log and its exports
void testTimecodeAndLog()
{
    std::printf ("\nTimecode and event log\n");

    // Drop frame: labels 00 and 01 skipped each minute but every tenth
    check (Timecode::label (1800, FrameRate::fps2997drop) == "00:01:00;02" && Timecode::label (17982, FrameRate::fps2997drop) == "00:10:00;00"
             && Timecode::label (1799, FrameRate::fps2997drop) == "00:00:59;29",
           "drop-frame labels", 0.0);
    bool roundTrip = true;

    for (long long f : { 0LL, 1799LL, 1800LL, 17981LL, 17982LL, 107892LL, 2589407LL })
    {
        int h, m, s, fr;
        std::sscanf (Timecode::label (f, FrameRate::fps2997drop).c_str(), "%d:%d:%d;%d", &h, &m, &s, &fr);
        roundTrip = roundTrip && Timecode::framesFromLabel (h, m, s, fr, FrameRate::fps2997drop) == f;
    }

    double parsed = 0.0;
    check (roundTrip && Timecode::label (25 * 3600, FrameRate::fps25) == "01:00:00:00"
             && Timecode::parse ("01:00:00:00", FrameRate::fps25, parsed) && std::abs (parsed - 3600.0) < 1e-9
             && ! Timecode::parse ("01:00:00:25", FrameRate::fps25, parsed) && ! Timecode::parse ("1:00:00", FrameRate::fps25, parsed),
           "labels and frame counts agree; typed labels are read and checked", 0.0);

    // LTC written then read, at every rate, under music-like noise 20 dB down
    for (int r = 0; r < (int) FrameRate::numRates; ++r)
    {
        const auto rate = (FrameRate) r;
        const long long start = Timecode::framesFromLabel (1, 0, 0, 0, rate);
        LtcWriter writer (sampleRate, rate, start, 0.3f);
        LtcReader reader (sampleRate);
        std::mt19937 rng (7);
        std::normal_distribution<double> hiss (0.0, 0.03);
        int frames = 0, wrong = 0;
        long long expected = -1;

        for (int i = 0; i < (int) (4.0 * sampleRate); ++i)
            if (reader.push ((float) (writer.next() + hiss (rng))))
            {
                const auto& f = reader.last();
                const long long n = Timecode::framesFromLabel (f.h, f.m, f.s, f.f, rate);

                if (expected >= 0 && n != expected)
                    ++wrong;

                expected = n + 1;
                ++frames;
            }

        const double fps = reader.last().framesPerSecond;
        std::printf ("  LTC %-8s: %d frames read, %d out of sequence, %.3f frames/s, read as %s, last %s\n", Timecode::name (rate), frames, wrong, fps,
                     Timecode::name (reader.rate()), Timecode::label (expected - 1, rate).c_str());
        check (frames >= (int) (3.9 * Timecode::real (rate)) - 2 && wrong == 0 && reader.rate() == rate,
               "LTC read back frame by frame, rate recognised", (double) wrong);
    }

    // The event log: an alert on C for 3 s, a short blip on L, a run of late LFE attacks
    EventLog log;
    const double step = 0.02;

    for (double t = 3600.0; t < 3610.0; t += step)
    {
        LogObservation x;
        x.hasBass = true;
        x.alert[1] = t >= 3602.0 && t < 3605.0 ? 0.8 : 0.0;
        x.alertHz[1] = 63.0;
        x.alertSign[1] = -1.0;
        x.alert[0] = t >= 3606.0 && t < 3606.1 ? 0.8 : 0.0;
        x.robustness = 80.0;

        if (std::abs (t - 3607.0) < step / 2 || std::abs (t - 3607.5) < step / 2 || std::abs (t - 3608.0) < step / 2)
        {
            TransientEvent e;
            e.inLfe = true;
            e.match = 0.9;
            e.delayMs = std::abs (t - 3607.5) < step / 2 ? 14.0 : 12.0;
            x.transients.push_back (e);
        }

        log.observe (t, step, x);
    }

    log.flush();
    const auto& ev = log.events();
    const bool alertOk = ev.size() == 2 && ev[0].kind == EventKind::phaseAlert && ev[0].channel == 1 && std::abs (ev[0].start - 3602.0) < 0.05
                      && std::abs (ev[0].end - 3605.0) < 0.05;
    const bool timingOk = ev.size() == 2 && ev[1].kind == EventKind::lfeTiming && ev[1].count == 3 && std::abs (ev[1].peak - 14.0) < 1e-9;
    const auto csv = log.toCsv (FrameRate::fps25, "Reel 1");
    const auto edl = log.toEdlMarkers (FrameRate::fps25, "Reel 1");
    std::printf ("%s%s", csv.c_str(), edl.c_str());
    check (alertOk && timingOk, "the log keeps the 3 s alert and one event for three late attacks, drops the 0.1 s blip", (double) ev.size());
    check (csv.find ("01:00:02:00,01:00:05:00") != std::string::npos && edl.find ("001  001      V     C        01:00:02:00 01:00:02:01") != std::string::npos
             && edl.find ("|D:75") != std::string::npos,
           "CSV and EDL markers carry the timecode and the length", 0.0);
}

// A reel analysed offline: the same engine as live, faster than real time
void testOfflineReel()
{
    std::printf ("\nOffline reel\n");

    // 60 s: screen bass throughout, the LFE an inverted copy of C from 20 to 40 s, unrelated otherwise
    const double seconds = 60.0;

    // Independent bass noises (15 to 150 Hz): multisines on one frequency grid would stay coherent
    const auto bassNoise = [] (unsigned seed)
    {
        auto s = noise (60.0, seed);
        const double lo = 1.0 - std::exp (-2.0 * pi * 150.0 / sampleRate), hi = 1.0 - std::exp (-2.0 * pi * 15.0 / sampleRate);
        double a = 0, b = 0, c = 0, d = 0, slow = 0;

        for (auto& v : s)
        {
            a += lo * (v - a); b += lo * (a - b); c += lo * (b - c); d += lo * (c - d);
            slow += hi * (d - slow);
            v = (float) (4.0 * (d - slow));
        }

        return s;
    };

    const auto l = bassNoise (31), c = bassNoise (32), lfeOwn = bassNoise (33);
    Signal lfe (lfeOwn.size());

    for (size_t i = 0; i < lfe.size(); ++i)
    {
        const double t = (double) i / sampleRate;
        lfe[i] = t >= 20.0 && t < 40.0 ? -c[i] : 0.5f * lfeOwn[i];
    }

    ReelSettings settings;
    settings.lfeGainDb = 0.0;
    size_t position = 0;
    const auto pull = [&] (float* out, int maxFrames)
    {
        const int n = (int) std::min ((size_t) maxFrames, l.size() - position);

        for (int i = 0; i < n; ++i, ++position)
        {
            out[i * 4 + 0] = l[position];
            out[i * 4 + 1] = c[position];
            out[i * 4 + 2] = l[position];
            out[i * 4 + 3] = lfe[position];
        }

        return n;
    };

    const auto started = std::chrono::steady_clock::now();
    const auto r = OfflineAnalyzer::analyse ("Reel 1", sampleRate, 3600.0, (long long) l.size(), pull, settings);
    const double took = std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();
    std::printf ("  60 s analysed in %.1f s (%.0f x real time): robustness mean %.0f, 10 %% %.0f, min %.0f, %.0f s under 50; alerts L/C/R %.0f/%.0f/%.0f s; %zu events\n",
                 took, seconds / took, r.robustnessMean, r.robustnessP10, r.robustnessMin, r.secondsUnder50, r.alertSeconds[0], r.alertSeconds[1],
                 r.alertSeconds[2], r.events.size());
    const LogEvent* onC = nullptr;

    for (const auto& e : r.events)
    {
        std::printf ("    %s - %s  %s %s: %s\n", Timecode::labelOfSeconds (e.start, FrameRate::fps25).c_str(), Timecode::labelOfSeconds (e.end, FrameRate::fps25).c_str(),
                     LogEvent::kindName (e.kind), LogEvent::channelName (e.channel), e.detail.c_str());

        if (e.kind == EventKind::phaseAlert && e.channel == 1 && (onC == nullptr || e.end - e.start > onC->end - onC->start))
            onC = &e;
    }

    check (onC != nullptr && onC->start > 3619.0 && onC->start < 3624.0 && onC->end > 3638.0 && onC->end < 3645.0,
           "the inverted LFE is logged on C, from about 01:00:20 to about 01:00:40 (plus the averaging)", onC != nullptr ? onC->start - 3600.0 : -1.0);
    check (std::none_of (r.events.begin(), r.events.end(), [] (const LogEvent& e) { return e.start < 3602.0; }),
           "nothing logged while the averages fill (the first 2 s)", r.events.empty() ? 0.0 : r.events[0].start - 3600.0);
    check (r.timeline.size() >= 59 && r.timeline[30] < r.timeline[10] - 10.0 && r.worst.size() >= 1 && r.worst[0].at > 3619.0 && r.worst[0].at < 3642.0,
           "the score dips while the LFE works against C; the worst moment is there", r.timeline.size() > 30 ? r.timeline[30] : -1.0);
    check (seconds / took > 5.0, "faster than real time", seconds / took);

    // The passages out of tolerance: one covers the inverted LFE (20 to 40 s, plus the averaging)
    const auto covering = std::find_if (r.worst.begin(), r.worst.end(), [] (const ReelReport::Moment& m) { return m.at < 3625.0 && m.end > 3638.0; });
    std::printf ("  %zu passages out of tolerance (%zu in all)", r.worst.size(), r.passagesTotal);

    for (const auto& m : r.worst)
        std::printf ("; %.0f-%.0f s, lowest %.0f", m.at - 3600.0, m.end - 3600.0, m.robustness);

    std::printf ("\n  bass per channel: L %.1f, C %.1f, R %.1f, LFE %.1f dBFS\n", r.channelBassDbfs[0], r.channelBassDbfs[1], r.channelBassDbfs[2], r.channelBassDbfs[3]);
    check (covering != r.worst.end() && covering->robustness < 50.0, "a passage covers the inverted LFE, with its lowest score", (double) r.worst.size());
    check (std::abs (r.channelBassDbfs[0] - r.channelBassDbfs[2]) < 0.5 && r.channelBassDbfs[1] > -60.0 && r.channelBassDbfs[3] > -60.0,
           "each channel's bass is reported (L and R alike here)", r.channelBassDbfs[0] - r.channelBassDbfs[2]);

    // 20 s of the 58 s judged work against C: more than a tenth of the bass time, the reel fails
    std::printf ("  verdict: %s; lowest short-term %.0f, %.0f s out of tolerance over %.0f s heard; integrated (information) %.0f\n",
                 r.verdict.pass ? "pass" : "fail", r.verdict.score, r.verdict.belowSeconds, r.verdict.gatedSeconds, r.verdict.integratedScore);

    // The LFE against C moves the bass by about 3 dB for 20 s: out of the 2 dB tolerance, the reel fails,
    // however short the passage against the rest (no averaging, no percentile)
    check (r.verdict.hasBass && ! r.verdict.pass && r.verdict.belowSeconds > 15.0 && r.verdict.belowSeconds < 30.0 && r.verdict.gatedSeconds > 50.0,
           "strict tolerance: 20 s out of tolerance in 57 s fail the reel, the time out of tolerance is reported", r.verdict.belowSeconds);
    check (r.verdict.integratedScore > r.verdict.score, "the integrated score (information) dilutes the passage, the verdict does not", r.verdict.integratedScore);
    const auto programme = OfflineAnalyzer::programmeVerdict ({ r, r });
    check (programme.pass == r.verdict.pass && std::abs (programme.belowSeconds - 2.0 * r.verdict.belowSeconds) < 0.05,
           "the programme's verdict takes every reel's short-term values", programme.belowSeconds);

    const auto html = OfflineAnalyzer::htmlReport ({ r }, FrameRate::fps25, "Test", true);
    check (html.find ("Reel 1") != std::string::npos && html.find ("<svg") != std::string::npos && html.find ("01:00:00:00") != std::string::npos,
           "the report has the reel, its timeline and its timecode", (double) html.size());
}

// Independent check of the playback chains: the same mix played through each
// system in the time domain (real biquad filters, real sample delays,
// polarity, gains), its band powers read from one FFT of the whole signal,
// against what the simulator works out from the averaged spectra and cross
// spectra. This proves the cross-spectrum convention, the filter models, the
// LFE gain and the band integration, independently of the formulas used.
namespace timedomain
{
    using cd = std::complex<double>;

    void fft (std::vector<cd>& a)
    {
        const size_t n = a.size();

        for (size_t i = 1, j = 0; i < n; ++i)
        {
            size_t bit = n >> 1;

            for (; j & bit; bit >>= 1)
                j ^= bit;

            j ^= bit;

            if (i < j)
                std::swap (a[i], a[j]);
        }

        for (size_t len = 2; len <= n; len <<= 1)
        {
            const cd w = std::polar (1.0, -2.0 * pi / (double) len);

            for (size_t i = 0; i < n; i += len)
            {
                cd wn (1.0);

                for (size_t k = 0; k < len / 2; ++k, wn *= w)
                {
                    const cd u = a[i + k], v = a[i + k + len / 2] * wn;
                    a[i + k] = u + v;
                    a[i + k + len / 2] = u - v;
                }
            }
        }
    }

    // RBJ cookbook biquads (bilinear transform, prewarped at the corner)
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

        static Biquad make (bool highPass, double hz, double q)
        {
            const double w = 2.0 * pi * hz / sampleRate, cw = std::cos (w), alpha = std::sin (w) / (2.0 * q), a0 = 1.0 + alpha;
            Biquad f;
            f.b0 = (highPass ? (1.0 + cw) : (1.0 - cw)) / 2.0 / a0;
            f.b1 = (highPass ? -(1.0 + cw) : (1.0 - cw)) / a0;
            f.b2 = f.b0;
            f.a1 = -2.0 * cw / a0;
            f.a2 = (1.0 - alpha) / a0;
            return f;
        }

        std::vector<double> apply (const std::vector<double>& x) const
        {
            std::vector<double> y (x.size());
            double x1 = 0, x2 = 0, y1 = 0, y2 = 0;

            for (size_t i = 0; i < x.size(); ++i)
            {
                y[i] = b0 * x[i] + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
                x2 = x1; x1 = x[i]; y2 = y1; y1 = y[i];
            }

            return y;
        }
    };

    std::vector<double> cascade (std::vector<double> x, bool highPass, double hz, std::initializer_list<double> qs)
    {
        for (double q : qs)
            x = Biquad::make (highPass, hz, q).apply (x);

        return x;
    }

    std::vector<double> lr4 (const std::vector<double>& x, bool highPass, double hz)  { return cascade (x, highPass, hz, { std::sqrt (0.5), std::sqrt (0.5) }); }

    // Band powers (20-30, 30-60, 60-90, 90-120 Hz) of a signal, from one FFT
    std::array<double, 4> bands (const std::vector<double>& x)
    {
        std::vector<cd> a (x.begin(), x.end());
        fft (a);
        std::array<double, 4> p {};

        for (size_t k = 1; k < a.size() / 2; ++k)
        {
            const double hz = (double) k * sampleRate / (double) a.size();

            for (int b = 0; b < 4; ++b)
                if (hz >= PlaybackSimulator::bandLimits[b] && hz < PlaybackSimulator::bandLimits[b + 1])
                    p[(size_t) b] += std::norm (a[k]);
        }

        return p;
    }
}

// The rating of a change: the ST 202 tolerance is never cut, even near threshold
static void testRateChange()
{
    std::printf ("rating of a level change (tolerance kept whole, then doublings of loudness)\n");
    using P = PlaybackSimulator;
    check (P::rateChange (-2.99, 3.0, 2.5) == 0.0 && P::rateChange (2.99, 3.0, 6.0) == 0.0,
           "within the tolerance: 0, even where 2.5 dB double the loudness (near threshold)", P::rateChange (-2.99, 3.0, 2.5));
    check (std::abs (P::rateChange (4.0, 1.0, 6.0) - 0.5) < 1e-12 && P::rateChange (7.0, 1.0, 6.0) == 1.0 && P::rateChange (-9.0, 1.0, 6.0) == 1.0,
           "beyond it: half a doubling past the tolerance rates 0.5, a whole one 1, either way", P::rateChange (4.0, 1.0, 6.0));
    double previous = 0.0, jump = 0.0;

    for (double db = 0.0; db < 12.0; db += 0.01)
    {
        const double r = P::rateChange (db, 3.0, 2.5);
        jump = std::max (jump, r - previous);
        previous = r;
    }

    check (jump < 0.01, "continuous: no jump at the tolerance, whatever the level", jump);
}

static void testTimeDomainReference()
{
    using namespace timedomain;
    std::printf ("playback chains against a time-domain reference (real filters and delays, one FFT)\n");

    // 2^21 samples (43.7 s): bass noise 5-160 Hz. C and the LFE share a part, the LFE 2.5 ms late;
    // L and R have bass of their own, unrelated.
    const size_t n = (size_t) 1 << 21;
    const auto bassNoise = [n] (unsigned seed)
    {
        std::mt19937 rng (seed);
        std::normal_distribution<double> dist (0.0, 0.1);
        std::vector<double> x (n);

        for (auto& v : x)
            v = dist (rng);

        x = cascade (x, true, 5.0, { std::sqrt (0.5), std::sqrt (0.5) });     // infra-bass under the 20-30 Hz band too
        return cascade (x, false, 160.0, { std::sqrt (0.5), std::sqrt (0.5) });
    };

    const auto shared = bassNoise (71), own = bassNoise (72), nl = bassNoise (73), nr = bassNoise (74);
    const size_t late = (size_t) std::lround (0.0025 * sampleRate);
    std::vector<double> c (shared), l (n), r (n), lfe (n, 0.0);

    for (size_t i = 0; i < n; ++i)
    {
        l[i] = 0.5 * nl[i];
        r[i] = 0.5 * nr[i];
        lfe[i] = (i >= late ? 0.3 * shared[i - late] : 0.0) + 0.15 * own[i];
    }

    Scene s;
    s.l.resize (n); s.c.resize (n); s.r.resize (n); s.lfe.resize (n);

    for (size_t i = 0; i < n; ++i)
    {
        s.l[i] = (float) l[i]; s.c[i] = (float) c[i]; s.r[i] = (float) r[i]; s.lfe[i] = (float) lfe[i];
    }

    // The simulator on every analysis once the averages are full, its band changes averaged
    // (the FFT reads the whole signal at once); and how much one reading scatters
    LfeEngine e (sampleRate, 1.0, 0.0);
    PlaybackSimulator sim;
    sim.tuning.audibility = false;
    sim.setEarStep (2.0 * blockSize / sampleRate);     // read as the app reads: following the ear
    const double lfeGainDb = 10.0, lfeGain = std::pow (10.0, lfeGainDb / 20.0);
    Translation t;
    std::vector<std::array<double, 4>> sums, squares, powers;
    int readings = 0;

    run (e, s, {}, [&] (double at)
    {
        if (at < 8.0)
            return;

        t = sim.compute (e.result(), PlaybackSimulator::Level::strong, lfeGainDb);
        sums.resize (t.chains.size());
        squares.resize (t.chains.size());
        powers.resize (t.chains.size());

        for (size_t k = 0; k < t.chains.size(); ++k)
            for (size_t b = 0; b < 4; ++b)
            {
                sums[k][b] += t.chains[k].bandChangeDb[b];
                squares[k][b] += t.chains[k].bandChangeDb[b] * t.chains[k].bandChangeDb[b];
                powers[k][b] += std::pow (10.0, t.chains[k].bandChangeDb[b] / 10.0);
            }

        ++readings;
    });

    double scatter = 0.0, scatterLow = 0.0;     // 30-120 Hz, and 20-30 Hz (fewer analysis bins)

    for (size_t k = 0; k < t.chains.size(); ++k)
        for (size_t b = 0; b < 4; ++b)
        {
            const double mean = sums[k][b] / readings;
            auto& into = b == 0 ? scatterLow : scatter;
            into = std::max (into, std::sqrt (std::max (0.0, squares[k][b] / readings - mean * mean)));
            t.chains[k].bandChangeDb[b] = mean;
        }

    std::vector<double> screen (n), heardLfe (n), reference (n);

    for (size_t i = 0; i < n; ++i)
    {
        screen[i] = l[i] + c[i] + r[i];
        heardLfe[i] = lfeGain * lfe[i];
        reference[i] = screen[i] + heardLfe[i];
    }

    const auto refBands = bands (reference);
    double worst = 0.0, worstLow = 0.0;
    std::string worstName;
    int compared = 0;

    for (const auto& chain : t.chains)
    {
        std::vector<double> sub, front;

        if (chain.kind == ChainResult::Kind::cinema)
        {
            const long shift = std::lround (chain.delayMs * 0.001 * sampleRate);
            sub.assign (n, 0.0);

            for (size_t i = 0; i < n; ++i)
            {
                const long j = (long) i - shift;

                if (j >= 0 && j < (long) n)
                    sub[i] = (chain.inverted ? -1.0 : 1.0) * heardLfe[(size_t) j];
            }

            if (chain.subHighPass)
                sub = cascade (sub, true, PlaybackSimulator::infraHighPassHz, { std::sqrt (0.5) });

            front = screen;
        }
        else if (chain.kind == ChainResult::Kind::bassManaged)
        {
            sub = lr4 (heardLfe, false, 120.0);

            if (chain.encoderFilter)
                sub = cascade (sub, false, 120.0, { 0.5098, 0.6013, 0.9000, 2.5629 });

            const auto low = lr4 (screen, false, chain.crossoverHz), high = lr4 (screen, true, chain.crossoverHz);
            front.resize (n);

            for (size_t i = 0; i < n; ++i)
                front[i] = low[i] + high[i];
        }
        else
            continue;

        std::vector<double> out (n);

        for (size_t i = 0; i < n; ++i)
            out[i] = front[i] + sub[i];

        const auto p = bands (out);

        for (int b = 0; b < 4; ++b)
        {
            const double timeDomain = 10.0 * std::log10 (p[(size_t) b] / refBands[(size_t) b]);
            const double diff = chain.bandChangeDb[(size_t) b] - timeDomain;
            ++compared;

            if (b == 0)
            {
                worstLow = std::max (worstLow, std::abs (diff));
                continue;
            }

            if (std::getenv ("SUBGUARD_VERBOSE") != nullptr)
                std::printf ("    %-50s band %d: simulated %+6.2f, time domain %+6.2f dB\n", chain.name.c_str(), b, chain.bandChangeDb[(size_t) b], timeDomain);

            if (std::abs (diff) > std::abs (worst))
            {
                worst = diff;
                worstName = chain.name + ", band " + std::to_string (b);
            }
        }
    }

    std::printf ("  %d band changes compared over %d readings. 30-120 Hz: largest difference of the mean %+.2f dB (%s), one reading scatters %.2f dB "
                 "at most (1 sigma). 20-30 Hz: %.2f dB, %.2f dB\n", compared, readings, worst, worstName.c_str(), scatter, worstLow, scatterLow);
    check (compared == 4 * 16 && std::abs (worst) < 0.25,
           "30-120 Hz: every cinema and bass-managed system matches its time-domain reference within 0.25 dB, per band (no bias)", worst);
    // What plays read on the window being played, the relation over 1.5 s: deep cancellations at
    // 20-30 Hz read about 0.5 dB short (-8.07 dB read about -7.5)
    check (worstLow < 0.6, "20-30 Hz: within 0.6 dB, deep cancellations included", worstLow);
    check (scatter <= PlaybackSimulator::measurementUncertaintyDb[1] && scatterLow <= PlaybackSimulator::measurementUncertaintyDb[0],
           "one reading scatters no more than the measurement uncertainty the decision rule uses (1 sigma per band)", std::max (scatter, scatterLow));

    // The asymmetric case decides the cross-spectrum convention: the LFE is 2.5 ms late, so the
    // system whose subwoofer is 2.5 ms early puts it back in time and gains the most bass
    double early = -1e9, lateGain = -1e9;

    for (const auto& chain : t.chains)
        if (chain.kind == ChainResult::Kind::cinema && ! chain.inverted && ! chain.subHighPass)
        {
            if (chain.delayMs == -2.5) early = chain.bandChangeDb[3];
            if (chain.delayMs == 2.5) lateGain = chain.bandChangeDb[3];
        }

    check (early > lateGain + 1.0, "an LFE recorded 2.5 ms late is realigned by the subwoofer 2.5 ms early, not the late one", early - lateGain);
}

// Absolute levels, ISO 226:2023, and what the chance-level correction costs
static void testCalibrationAndIso226()
{
    using namespace timedomain;
    std::printf ("absolute level, ISO 226:2023 against published values, chance-level correction\n");
    PlaybackSimulator sim;
    sim.tuning.audibility = false;

    // -20 dBFS RMS in one screen channel is the listening level (85 dB(C)), band by band
    double worstSine = 0.0;

    for (double hz : { 25.0, 45.0, 75.0, 100.0 })
    {
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.c = sine (hz, -20.0 + 10.0 * std::log10 (2.0), 10.0);
        run (e, s);
        worstSine = std::max (worstSine, std::abs (sim.compute (e.result()).bassSplDb - 85.0));
    }

    std::printf ("  sine at -20 dBFS RMS, 25 to 100 Hz: within %.2f dB of 85 dB SPL\n", worstSine);
    check (worstSine < 0.2, "a sine at -20 dBFS RMS reads 85 dB SPL (the calibration of SMPTE RP 200), 25 to 100 Hz", worstSine);

    // Noise: each band's level against its mean square from one FFT (Parseval)
    {
        const size_t n = (size_t) 1 << 20;
        std::mt19937 rng (5);
        std::normal_distribution<double> dist (0.0, 0.1);
        std::vector<double> x (n);

        for (auto& v : x)
            v = dist (rng);

        x = cascade (x, true, 15.0, { std::sqrt (0.5), std::sqrt (0.5) });
        x = cascade (x, false, 160.0, { std::sqrt (0.5), std::sqrt (0.5) });
        const auto p = bands (x);
        Scene s;
        s.c.assign (x.begin(), x.end());
        LfeEngine e (sampleRate, 1.0, 0.0);
        PlaybackSimulator follower;
        follower.setEarStep (2.0 * blockSize / sampleRate);
        double power[4] = {};
        int count = 0;

        // The level read moment by moment, following the ear, then its mean (in power) over the noise
        run (e, s, {}, [&] (double at)
        {
            const auto now = follower.compute (e.result());

            if (at < 2.0)
                return;

            for (int b = 0; b < 4; ++b)
                power[b] += std::pow (10.0, now.bandSplDb[(size_t) b] / 10.0);
            ++count;
        });

        double worst = 0.0;

        for (int b = 0; b < 4; ++b)
            worst = std::max (worst, std::abs (10.0 * std::log10 (power[b] / std::max (count, 1))
                                               - (85.0 + 20.0 + 10.0 * std::log10 (2.0 * p[(size_t) b] / ((double) n * (double) n)))));

        std::printf ("  noise, four bands: within %.2f dB of the FFT\n", worst);
        check (worst < 0.5, "band levels of noise match the FFT within 0.5 dB", worst);
    }

    // ISO 226:2023: the threshold (2.4 phon) is Tf of Table 1; 40 phon within 0.6 dB of ISO 226:2003
    // (the difference the 2023 edition states); phon -> dB -> phon exact
    {
        const double f[] = { 20, 25, 31.5, 40, 50, 63, 80, 100, 125 };
        const double tf[] = { 78.1, 68.7, 59.5, 51.1, 44.0, 37.5, 31.5, 26.5, 22.1 };
        const double c40[] = { 99.85, 93.94, 88.17, 82.63, 77.78, 73.08, 68.48, 64.37, 60.59 };
        double threshold = 0.0, contour = 0.0, round = 0.0;

        for (int i = 0; i < 9; ++i)
        {
            threshold = std::max (threshold, std::abs (PlaybackSimulator::iso226Spl (f[i], 2.4) - tf[i]));
            contour = std::max (contour, std::abs (PlaybackSimulator::iso226Spl (f[i], 40.0) - c40[i]));

            for (double phon = 10.0; phon <= 90.0; phon += 10.0)
                round = std::max (round, std::abs (PlaybackSimulator::iso226Phon (f[i], PlaybackSimulator::iso226Spl (f[i], phon)) - phon));
        }

        std::printf ("  ISO 226: threshold %.3f dB from Tf, 40 phon %.2f dB from the 2003 contour, round trip %.1e phon\n", threshold, contour, round);
        check (threshold < 0.01 && contour < 0.6 && round < 1e-6, "ISO 226:2023 reproduces Tf, the 40 phon contour, and inverts exactly", contour);
    }

    // The cross term is taken as measured: unrelated signals interfere by chance over the window,
    // and that is reported as the time domain gives it:
    // an LFE 6 dB under the screen, a share rho coherent with it, the inverted subwoofer against
    // the time domain
    {
        const size_t n = (size_t) 1 << 20;
        const auto bn = [n] (unsigned seed)
        {
            std::mt19937 rng (seed);
            std::normal_distribution<double> dist (0.0, 0.1);
            std::vector<double> x (n);

            for (auto& v : x)
                v = dist (rng);

            x = cascade (x, true, 15.0, { std::sqrt (0.5), std::sqrt (0.5) });
            return cascade (x, false, 160.0, { std::sqrt (0.5), std::sqrt (0.5) });
        };

        const auto a = bn (11), b = bn (12);
        const double g = std::sqrt (10.0);
        double worstWeak = 0.0, worstStrong = 0.0, unrelated = 0.0;

        for (double rho : { 0.0, 0.1, 0.2, 0.3, 0.6 })
        {
            std::vector<double> lfe (n), ref (n), inv (n);
            Scene s;
            s.c.resize (n);
            s.lfe.resize (n);

            for (size_t i = 0; i < n; ++i)
            {
                lfe[i] = 0.5 / g * (rho * a[i] + std::sqrt (1.0 - rho * rho) * b[i]);
                ref[i] = a[i] + g * lfe[i];
                inv[i] = a[i] - g * lfe[i];
                s.c[i] = (float) a[i];
                s.lfe[i] = (float) lfe[i];
            }

            const auto pr = bands (ref), pi = bands (inv);
            LfeEngine e (sampleRate, 1.0, 0.0);
            double sum = 0.0, truth = 0.0;
            int k = 0;

            run (e, s, {}, [&] (double at)
            {
                if (at < 6.0)
                    return;

                for (const auto& c : sim.compute (e.result()).chains)
                    if (c.kind == ChainResult::Kind::cinema && c.inverted && c.delayMs == 0.0 && ! c.subHighPass)
                        sum += c.bandChangeDb[2];

                ++k;
            });

            truth = 10.0 * std::log10 (pi[2] / pr[2]);
            const double error = std::abs (sum / k - truth);

            if (rho == 0.0)
                unrelated = error;
            else if (rho < 0.25)
                worstWeak = std::max (worstWeak, error);
            else
                worstStrong = std::max (worstStrong, error);
        }

        std::printf ("  cross term as measured, against the time domain: unrelated %.2f dB from it; 10-20 %% shared %.2f dB; 30 %% and more %.2f dB\n",
                     unrelated, worstWeak, worstStrong);
        check (unrelated < 0.3 && worstWeak < 0.3 && worstStrong < 0.3,
               "the interference of an LFE, related or not, is what the time domain gives, within 0.3 dB", std::max ({ unrelated, worstWeak, worstStrong }));
    }
}

// Conformance vectors: every built-in test signal must give its verdict and its score
static void testConformance()
{
    std::printf ("conformance vectors (the test signals through the offline analysis, default settings)\n");
    const auto& vectors = Conformance::vectors();
    check (vectors.size() == TestSignals::all().size(), "one vector for each test signal", (double) vectors.size());

    for (const auto& scene : TestSignals::all())
    {
        const auto it = std::find_if (vectors.begin(), vectors.end(), [&] (const ConformanceVector& v) { return v.file == scene.file; });

        if (it == vectors.end())
        {
            check (false, ("a vector for " + scene.file).c_str(), 0.0);
            continue;
        }

        const auto r = Conformance::run (scene);
        const bool ok = Conformance::meets (r, *it);
        std::printf ("  %-36s expected %-16s %5.1f +/- %.0f, found %-16s %5.1f%s\n", scene.file.c_str(), Conformance::name (it->verdict), it->score,
                     it->tolerance, Conformance::name (ConformanceVector::found (r)), r.verdict.integratedScore, ok ? "" : "  <--");
        std::printf ("      lowest %.1f, %.1f s refused, %.1f s within the uncertainty, of %.1f s\n", r.verdict.score, r.verdict.refusedSeconds,
                     r.verdict.doubtSeconds, r.verdict.gatedSeconds);
        check (ok, ("conformance: " + scene.file).c_str(), r.verdict.integratedScore);
    }
}

// The verdict: every short-term value heard within the tolerance
static void testVerdict()
{
    std::printf ("verdict (every short-term value heard within the tolerance)\n");

    // Blocks of 0.1 s: `seconds` of a score at a level, heard or not
    struct Part { double seconds, score, levelDb, heard; };
    const auto run = [] (std::initializer_list<Part> parts)
    {
        Verdict v (0.1);

        for (const auto& p : parts)
            for (int i = 0; i < (int) std::lround (p.seconds / 0.1); ++i)
                v.add (p.score, true, p.heard, p.levelDb);

        return v.result();
    };

    const auto clean = run ({ { 60.0, 100.0, 80.0, 1.0 } });
    check (clean.hasBass && clean.pass && clean.score == 100.0 && std::abs (clean.gatedSeconds - 60.0) < 0.15, "100 throughout: pass", clean.gatedSeconds);

    // Any time out of tolerance fails, and is counted
    const auto shortFault = run ({ { 50.0, 100.0, 80.0, 1.0 }, { 2.0, 40.0, 80.0, 1.0 }, { 48.0, 100.0, 80.0, 1.0 } });
    check (! shortFault.pass && std::abs (shortFault.belowSeconds - 2.0) < 0.15 && shortFault.score == 40.0,
           "2 s out of tolerance in 100 s: fail, 2 s counted, lowest 40", shortFault.belowSeconds);
    const auto rounded = run ({ { 50.0, 100.0, 80.0, 1.0 }, { 5.0, 99.6, 80.0, 1.0 } });
    check (rounded.pass, "99.6 is 100 once rounded: within the tolerance", rounded.score);

    // Bass the median listener does not hear cannot fail
    const auto unheard = run ({ { 35.0, 100.0, 80.0, 1.0 }, { 30.0, 0.0, 80.0, 0.2 }, { 35.0, 100.0, 80.0, 1.0 } });
    check (unheard.pass, "bass heard by a fifth of listeners does not count", unheard.score);

    Verdict silent (0.1);

    for (int i = 0; i < 100; ++i)
        silent.add (0.0, false, 0.0, -300.0);

    const auto none = silent.result();
    check (! none.hasBass && none.pass, "no bass: nothing to judge", none.gatedSeconds);

    // Decision rule with the measurement uncertainty (JCGM 106, ISO 14253-1)
    std::vector<Verdict::ShortTerm> doubt (100, Verdict::ShortTerm { 90.0, 80.0, 95.0, 80.0 });
    doubt[40] = { 45.0, 80.0, 55.0, 30.0 };     // under 50 as measured, 55 with U in its favour
    const auto unsure = Verdict::evaluate (doubt, 0.1);
    check (! unsure.pass && unsure.inconclusive && unsure.refusedSeconds == 0.0 && std::abs (unsure.doubtSeconds - 0.1) < 1e-9,
           "under 50 but not proven with the uncertainty: inconclusive", unsure.doubtSeconds);
    doubt[41] = { 40.0, 80.0, 48.0, 20.0 };     // under 50 even in its favour
    const auto proven = Verdict::evaluate (doubt, 0.1);
    check (! proven.pass && ! proven.inconclusive && std::abs (proven.refusedSeconds - 0.1) < 1e-9, "under 50 even with the uncertainty: fail",
           proven.refusedSeconds);
    check (std::abs (PlaybackSimulator::expandedUncertaintyDb (0, false) - 2.7) < 1e-12 && std::abs (PlaybackSimulator::expandedUncertaintyDb (1, true) - 2.0 * std::hypot (0.85, 0.12)) < 1e-12,
           "expanded uncertainty: k = 2 on the measured scatter", PlaybackSimulator::expandedUncertaintyDb (0, false));
}

// The small systems: where the bass sits decides what survives; headphones keep L against R
// Zwicker loudness (ISO 532-1:2017, stationary sounds): the reference test of Annex B.2, then the score in that mode
void testZwicker()
{
    std::printf ("\nZwicker loudness (ISO 532-1)\n");

    // Annex B.2, test signal 1: 28 third-octave levels, free field: N = 83.2957 sone, LN = 103.80 phon,
    // N' = 5.3272, 7.3877, 7.5599, 7.2802, 6.1602 sone/Bark at 0.1, 1.0, 1.9, 2.9, 3.3 Bark
    {
        const std::array<double, Loudness532::numThirdOctaves> levels { { -60, -60, 78, 79, 89, 72, 80, 89, 75, 87, 85, 79, 86, 80,
                                                                         71, 70, 72, 71, 72, 74, 69, 65, 67, 77, 68, 58, 45, 30 } };
        std::array<double, Loudness532::numBark> specific {};
        const double n = Loudness532::loudness (levels, false, &specific);
        const double expected[5] = { 5.3272, 7.3877, 7.5599, 7.2802, 6.1602 };
        const int at[5] = { 0, 9, 18, 28, 32 };
        double worst = 0.0;

        for (int i = 0; i < 5; ++i)
            worst = std::max (worst, std::abs (specific[(size_t) at[i]] - expected[i]));

        std::printf ("  Annex B.2 test signal 1: %.4f sone (expected 83.2957), %.2f phon (103.80), specific loudness off by %.5f at most\n",
                     n, Loudness532::phonOf (n), worst);
        check (std::abs (n - 83.2957) < 0.001 && std::abs (Loudness532::phonOf (n) - 103.80) < 0.01 && worst < 0.001,
               "ISO 532-1 Annex B.2: the port gives the reference program's loudness", n);
    }

    // The score with the Zwicker model: the anchors hold
    {
        const auto mixOf = [] (double lfeGain)
        {
            Signal f = noise (8.0, 61);
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene sc;
            sc.c = f;
            sc.lfe = scaled (f, lfeGain);
            run (e, sc);
            return e.result();
        };

        PlaybackSimulator zwicker;
        zwicker.tuning.zwicker = true;
        zwicker.tuning.moore = false;       // Zwicker only when the ear (Moore) is switched off
        const auto alone = zwicker.compute (mixOf (0.0)), identical = zwicker.compute (mixOf (0.316));
        std::printf ("  Zwicker model: screen alone %.0f (%.2f sone of bass), LFE identical to the screen %.0f\n",
                     alone.robustness, alone.referenceSone, identical.robustness);
        check (alone.zwicker && alone.referenceSone > 0.0 && alone.robustness > 99.0 && identical.robustness < 1.0,
               "Zwicker model: screen alone 100, an LFE identical to the screen 0", identical.robustness);
    }

    // Room Sim with the Zwicker model: each seat rated on the loudness of its bass. An LFE unrelated to the
    // screen (10 dB under) keeps the rooms high; the same LFE copied on the screen lowers them, as band by band
    {
        const auto mixOf = [] (double shared)
        {
            Signal f = noise (8.0, 71), other = noise (8.0, 72);
            LfeEngine e (sampleRate, 1.0, 0.0);
            Scene sc;
            sc.c = f;
            sc.lfe = scaled (sum (scaled (f, shared), scaled (other, std::sqrt (1.0 - shared * shared))), std::pow (10.0, -10.0 / 20.0));
            run (e, sc);
            return e.result();
        };

        const auto meanOf = [] (const RoomSimResult& r)
        {
            double total = 0.0;
            int count = 0;

            for (const auto& room : r.rooms)
                if (! room.otherSystem)
                {
                    total += room.roomScore;
                    ++count;
                }

            return count > 0 ? total / count : -1.0;
        };

        PlaybackSimulator bands, zwicker;
        zwicker.tuning.zwicker = true;
        zwicker.tuning.moore = false;       // Zwicker only when the ear (Moore) is switched off
        RoomSimulator rooms;
        const auto apart = mixOf (0.0), copied = mixOf (1.0);
        const double bandsApart = meanOf (rooms.compute (apart, bands.compute (apart), bands.tuning, PlaybackSimulator::Level::strong, 10.0));
        const double bandsCopied = meanOf (rooms.compute (copied, bands.compute (copied), bands.tuning, PlaybackSimulator::Level::strong, 10.0));
        const auto started = std::chrono::steady_clock::now();
        const double zwApart = meanOf (rooms.compute (apart, zwicker.compute (apart), zwicker.tuning, PlaybackSimulator::Level::strong, 10.0));
        const double ms = 1000.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();
        const double zwCopied = meanOf (rooms.compute (copied, zwicker.compute (copied), zwicker.tuning, PlaybackSimulator::Level::strong, 10.0));
        std::printf ("  Room Sim, mean of the fifteen rooms: LFE unrelated %.0f (bands) / %.0f (Zwicker), copied on the screen %.0f / %.0f; "
                     "%.0f ms per update with Zwicker\n", bandsApart, zwApart, bandsCopied, zwCopied, ms);
        check (zwApart > 90.0 && zwCopied < zwApart - 10.0,
               "Room Sim with the Zwicker model: an unrelated LFE keeps the rooms high, a copied one lowers them", zwCopied);
    }
}

void testSmallSystems()
{
    std::printf ("\nFold-downs and small systems\n");
    PlaybackSimulator sim;

    const auto toneMix = [] (double hz)
    {
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = s.r = sine (hz, -20.0, 8.0);
        run (e, s);
        return e.result();
    };

    const auto deep = sim.compute (toneMix (35.0)), high = sim.compute (toneMix (105.0));
    const char* names[] = { "small speakers", "TV", "laptop" };
    const int which[] = { PlaybackSimulator::smallSpeakers, PlaybackSimulator::tvSpeakers, PlaybackSimulator::laptop };
    bool ordered = true;

    for (int k = 0; k < 3; ++k)
    {
        const auto& d = deep.others[(size_t) which[k]];
        const auto& h = high.others[(size_t) which[k]];
        std::printf ("  %-14s: bass at 35 Hz %+.1f dB (score %.0f), at 105 Hz %+.1f dB (score %.0f)\n", names[k], d.changeDb,
                     100.0 * (1.0 - d.penalty), h.changeDb, 100.0 * (1.0 - h.penalty));
        ordered = ordered && d.changeDb < h.changeDb - 6.0;
    }

    check (ordered && deep.others[PlaybackSimulator::laptop].changeDb < deep.others[PlaybackSimulator::tvSpeakers].changeDb
             && deep.others[PlaybackSimulator::tvSpeakers].changeDb < deep.others[PlaybackSimulator::smallSpeakers].changeDb,
           "deep bass is lost first, and the smaller the system the more", deep.others[PlaybackSimulator::laptop].changeDb);

    // L against R: lost on a PA, kept on headphones
    {
        Signal x, xq;
        quadraturePair (8.0, 44, x, xq);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.l = x;
        s.r = scaled (x, -1.0);
        run (e, s);
        const auto t = sim.compute (e.result());
        std::printf ("  L against R: stereo PA %+.1f dB, headphones %+.1f dB\n", t.others[PlaybackSimulator::stereoPaNoLfe].changeDb,
                     t.others[PlaybackSimulator::headphones].changeDb);
        check (t.others[PlaybackSimulator::stereoPaNoLfe].changeDb < -20.0 && std::abs (t.others[PlaybackSimulator::headphones].changeDb) < 0.3,
               "an opposition of L and R is lost on a PA, not on headphones (each ear on its own)", t.others[PlaybackSimulator::headphones].changeDb);
    }
}

// Checks of the delivered file: true peak, clipping, DC, LFE above 120 Hz, infra
void testDeliverables()
{
    std::printf ("\nDeliverable checks\n");
    const int n = (int) (10.0 * sampleRate);
    const std::vector<std::string> labels { "L", "C", "R", "LFE", "Ls" };

    const auto run = [&] (bool faulty)
    {
        std::vector<std::vector<float>> ch (5, std::vector<float> ((size_t) n, 0.0f));

        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / sampleRate;
            ch[0][(size_t) i] = (float) (0.1 * std::sin (2.0 * pi * 50.0 * t));
            ch[1][(size_t) i] = (float) (0.1 * std::sin (2.0 * pi * 70.0 * t) + (faulty ? 0.005 : 0.0));
            // A quarter of the sample rate, 45 degrees off: samples at 0.71 of the true peak
            ch[2][(size_t) i] = (float) ((faulty ? 0.95 : 0.5) * std::sin (2.0 * pi * 0.25 * i + pi / 4.0));
            ch[3][(size_t) i] = (float) (faulty ? 0.45 * std::sin (2.0 * pi * 40.0 * t) + 0.25 * std::sin (2.0 * pi * 200.0 * t) + 0.25 * std::sin (2.0 * pi * 10.0 * t)
                                                : 0.1 * std::sin (2.0 * pi * 40.0 * t));
            ch[4][(size_t) i] = (float) (0.05 * std::sin (2.0 * pi * 80.0 * t));
        }

        if (faulty)
            for (int i = 0; i < 5; ++i)
                ch[0][(size_t) (2 * (int) sampleRate + i)] = 1.0f;

        DeliverableChecks checks (sampleRate, labels, 3600.0, false);
        std::vector<const float*> ptr;

        for (auto& c : ch)
            ptr.push_back (c.data());

        for (int pos = 0; pos < n; pos += 4096)
        {
            std::vector<const float*> at;

            for (auto* p : ptr)
                at.push_back (p + pos);

            checks.push (at.data(), std::min (4096, n - pos));
        }

        std::vector<LogEvent> events;
        const double rTrue = checks.truePeakDb (2), rSample = checks.samplePeakDb (2);
        auto findings = checks.finish (&events);
        return std::make_tuple (findings, events, rTrue, rSample);
    };

    const auto [clean, cleanEvents, cleanTrue, cleanSample] = run (false);
    const auto [bad, badEvents, badTrue, badSample] = run (true);

    for (const auto& f : bad)
        std::printf ("  %-50s %-4s %s%s\n", f.name.c_str(), f.pass ? "ok" : "FAIL", f.result.c_str(),
                     f.at >= 0.0 ? (" at " + Timecode::labelOfSeconds (f.at, FrameRate::fps25)).c_str() : "");

    std::printf ("  a sine at a quarter of the rate: sample peak %.2f dBFS, true peak %.2f dBTP (expected %.2f)\n", badSample, badTrue, 20.0 * std::log10 (0.95));
    check (std::all_of (clean.begin(), clean.end(), [] (const DeliverableFinding& f) { return f.pass; }) && cleanEvents.empty(),
           "a clean file passes every check", (double) cleanEvents.size());
    const auto fatal = (size_t) std::count_if (bad.begin(), bad.end(), [] (const DeliverableFinding& f) { return f.fatal; });
    const auto failedChecks = (size_t) std::count_if (bad.begin(), bad.end(), [] (const DeliverableFinding& f) { return ! f.pass; });
    check (fatal == 2 && failedChecks == 2 && badEvents.size() == 2,
           "only the sourced limit fails (true peak and LFE peak, EBU R 128); clipping, DC, LFE above 120 Hz and infra are measured, as information",
           (double) badEvents.size());
    check (bad[3].result.find ("0.500") != std::string::npos && bad[4].result.find ("BS.775") != std::string::npos && bad[5].result.find ("BS.1548") != std::string::npos,
           "the information gives the measure and its reference (DC 0.5 %, BS.775, BS.1548)", 0.0);
    check (std::abs (badTrue - 20.0 * std::log10 (0.95)) < 0.3 && badSample < badTrue - 2.5,
           "true peak read between the samples (4x oversampling)", badTrue);
    check (std::abs (bad[2].at - 3602.0) < 0.01, "the clipping is placed in time", bad[2].at - 3600.0);
}

// Your stage: subwoofer and screen speaker measured with a sweep, their sum around the crossover
void testStageAlignment()
{
    std::printf ("\nStage: subwoofer / screen alignment\n");
    StageAlignment::Sweep sw;
    sw.sampleRate = sampleRate;
    const auto sweep = StageAlignment::makeSweep (sw);

    // A biquad from the RBJ cookbook
    struct Bq { double b0, b1, b2, a1, a2, z1 = 0, z2 = 0; double run (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; } };
    const auto make = [] (bool hp, double hz, double q)
    {
        const double w = 2.0 * pi * hz / sampleRate, c = std::cos (w), al = std::sin (w) / (2.0 * q), a0 = 1.0 + al;
        Bq b { hp ? (1 + c) / 2 / a0 : (1 - c) / 2 / a0, hp ? -(1 + c) / a0 : (1 - c) / a0, hp ? (1 + c) / 2 / a0 : (1 - c) / 2 / a0, -2 * c / a0, (1 - al) / a0 };
        return b;
    };

    // What the microphone hears: 7 ms of system latency for both; the screen 10 ms away, rolling off under 50 Hz;
    // the subwoofer 14 ms away, 4th-order low-pass at 90 Hz, wired inverted, with a reflection 6 ms later
    const auto record = [&] (bool subwoofer, double extraSubMs, bool invert)
    {
        const size_t total = sweep.size() + (size_t) (sw.tailSeconds * sampleRate);
        std::vector<float> out (total, 0.0f);
        std::vector<Bq> chain = subwoofer ? std::vector<Bq> { make (false, 90.0, 0.5412), make (false, 90.0, 1.3066) } : std::vector<Bq> { make (true, 50.0, 0.7071) };
        const double delayMs = 7.0 + (subwoofer ? 14.0 + extraSubMs : 10.0);
        const auto delay = (size_t) (delayMs * 0.001 * sampleRate), echo = (size_t) (0.006 * sampleRate);
        std::mt19937 rng (5);
        std::normal_distribution<double> hiss (0.0, 0.0005);

        for (size_t i = 0; i < total; ++i)
        {
            double x = i < sweep.size() ? sweep[i] : 0.0;

            for (auto& b : chain)
                x = b.run (x);

            x *= subwoofer && invert ? -1.0 : 1.0;

            if (i + delay < total)
                out[i + delay] += (float) x;

            if (subwoofer && i + delay + echo < total)
                out[i + delay + echo] += (float) (0.4 * x);

            out[i] += (float) hiss (rng);
        }

        return out;
    };

    const auto screenIr = StageAlignment::impulseResponse (sweep, record (false, 0.0, false));
    const auto subIr = StageAlignment::impulseResponse (sweep, record (true, 0.0, true));
    const auto r = StageAlignment::analyse (screenIr, subIr, sampleRate);
    std::printf ("  arrivals: screen %.1f ms, subwoofer %.1f ms; crossover %.0f Hz; sum there %.1f dB as it is (inverted would be better: %s), "
                 "best %.1f dB with the subwoofer %s and %+.2f ms\n",
                 r.screenArrivalMs, r.subArrivalMs, r.crossoverHz, r.sumNowDb, r.nowInverted ? "yes" : "no", r.sumBestDb,
                 r.bestInverted ? "inverted" : "in polarity", r.bestDelayMs);
    check (r.valid && std::abs (r.screenArrivalMs - 17.0) < 1.5 && r.subArrivalMs > r.screenArrivalMs + 2.0,
           "the sweep gives each speaker's response and its arrival", r.screenArrivalMs);
    check (r.crossoverHz > 45.0 && r.crossoverHz < 120.0 && r.nowInverted && r.sumBestDb > r.sumNowDb + 3.0 && r.sumBestDb > -1.5,
           "the wrong polarity is seen, and a delay and polarity that make the sum whole are found", r.sumBestDb);

    // Put right as advised (relative to the subwoofer as it was: inverted), measured again: nothing left to gain
    const auto fixedIr = StageAlignment::impulseResponse (sweep, record (true, r.bestDelayMs, ! r.bestInverted));
    const auto again = StageAlignment::analyse (screenIr, fixedIr, sampleRate);
    std::printf ("  set as advised: sum %.1f dB, best %.1f dB at %+.2f ms\n", again.sumNowDb, again.sumBestDb, again.bestDelayMs);
    check (again.sumNowDb > again.sumBestDb - 0.3 && ! again.bestInverted && std::abs (again.bestDelayMs) < 0.5,
           "once set as advised, the measurement finds nothing more to change", again.bestDelayMs);
}

// ---------------------------------------------------------------------------
// Channel order from the file's own metadata (ADM, iXML, channel mask)
namespace wavbuild
{
    void put16 (std::string& s, unsigned v) { s += (char) (v & 255); s += (char) ((v >> 8) & 255); }
    void put32 (std::string& s, unsigned long v) { for (int i = 0; i < 4; ++i) s += (char) ((v >> (8 * i)) & 255); }

    std::string chunk (const std::string& id, const std::string& body)
    {
        std::string c = id;
        put32 (c, (unsigned long) body.size());
        c += body;
        if (body.size() & 1) c += '\0';
        return c;
    }

    std::string fmt (int channels, unsigned long mask, bool extensible)
    {
        std::string b;
        put16 (b, extensible ? 0xFFFE : 1); put16 (b, (unsigned) channels); put32 (b, 48000); put32 (b, 48000ul * 3 * channels);
        put16 (b, (unsigned) (3 * channels)); put16 (b, 24);
        if (extensible) { put16 (b, 22); put16 (b, 24); put32 (b, mask); b += std::string (16, '\1'); }
        return chunk ("fmt ", b);
    }

    std::string ixml (const std::vector<std::string>& names)
    {
        std::string x = "<?xml version=\"1.0\"?><BWFXML><TRACK_LIST><TRACK_COUNT>" + std::to_string (names.size()) + "</TRACK_COUNT>";
        for (size_t i = 0; i < names.size(); ++i)
            x += "<TRACK><CHANNEL_INDEX>" + std::to_string (i + 1) + "</CHANNEL_INDEX><INTERLEAVE_INDEX>" + std::to_string (i + 1)
                 + "</INTERLEAVE_INDEX><NAME>" + names[i] + "</NAME></TRACK>";
        return chunk ("iXML", x + "</TRACK_LIST></BWFXML>");
    }

    std::string chna (const std::vector<std::string>& refs)
    {
        std::string b;
        put16 (b, (unsigned) refs.size()); put16 (b, (unsigned) refs.size());
        for (size_t i = 0; i < refs.size(); ++i)
        {
            put16 (b, (unsigned) (i + 1));
            char uid[13]; std::snprintf (uid, sizeof (uid), "ATU_%08X", (unsigned) i + 1);
            b += std::string (uid, 12) + refs[i] + "AP_00010003" + '\0';
        }
        return chunk ("chna", b);
    }

    std::string riff (const std::string& chunks, const std::string& form = "RIFF")
    {
        std::string f = form;
        put32 (f, form == "RIFF" ? (unsigned long) (chunks.size() + 4) : 0xFFFFFFFFul);
        return f + "WAVE" + chunks;
    }

    std::vector<ChannelDeclaration> read (const std::string& bytes, int n)
    {
        std::istringstream in (bytes);
        return ChannelMetadata::read (in, n);
    }
}

static void testNoLfe()
{
    std::printf ("no LFE: nothing to judge\n");
    const auto run = [] (double lfeAmount, double sign)
    {
        const auto bass = noise (6.0, 41);
        LfeEngine e (sampleRate, 1.0, 0.0);
        Scene s;
        s.c = bass;
        s.lfe = scaled (bass, sign * lfeAmount);
        ::run (e, s);
        PlaybackSimulator sim;
        return sim.compute (e.result());
    };

    const auto silent = run (0.0, 1.0), faint = run (1e-4, 1.0), inverted = run (0.1, -1.0);
    std::printf ("  LFE silent: %s; -80 dB faint copy: %s; copy 10 dB under the screen, inverted: robustness %.0f (LFE heard alone %.2f)\n",
                 silent.noLfe ? "no score" : "scored", faint.noLfe ? "no score" : "scored", inverted.robustness, inverted.lfeHeard);
    check (silent.noLfe && ! silent.hasBass, "an empty LFE: nothing to judge", silent.robustness);
    check (faint.noLfe, "an LFE that is not heard and cannot move the screen's bass: nothing to judge", faint.lfeHeard);
    check (! inverted.noLfe && inverted.hasBass, "an LFE that cancels heard screen bass is judged", inverted.robustness);
}

static void testChannelMetadata()
{
    using namespace wavbuild;
    std::printf ("channel order from the file's metadata\n");
    const std::string data = chunk ("data", std::string (6 * 3 * 10, '\0'));

    // The channel mask of a 5.1 WAV: L R C LFE Ls Rs
    {
        const auto d = ChannelMetadata::decide (read (riff (fmt (6, 0x60F, true) + data), 6), 6, false);
        check (d.settled && d.channel == std::array<int, 4> { { 0, 2, 1, 3 } } && d.source == "WAV channel mask", "5.1 channel mask: L 1, C 3, R 2, LFE 4", 0.0);
    }

    // No mask, no names: nothing is declared, nothing is settled (no default layout)
    {
        const auto found = read (riff (fmt (6, 0, false) + data), 6);
        check (found.empty() && ! ChannelMetadata::decide (found, 6, false).settled, "a plain 6-channel WAV declares no order", 0.0);
    }

    // iXML names in film order against a WAV mask: they disagree, the user is asked
    {
        const auto d = ChannelMetadata::decide (read (riff (fmt (6, 0x60F, true) + ixml ({ "L", "C", "R", "Ls", "Rs", "LFE" }) + data), 6), 6, false);
        check (! d.settled && ! d.conflict.empty() && d.channel == std::array<int, 4> { { 0, 1, 2, 5 } },
               "iXML (film order) against the mask (WAV order): not settled, iXML proposed", 0.0);
        std::printf ("  conflict: %s\n", d.conflict.c_str());
    }

    // iXML alone, names as a DAW writes them
    {
        const auto d = ChannelMetadata::decide (read (riff (fmt (4, 0, false) + ixml ({ "Print_L", "Print_R", "Print C", "Print.LFE" }) + data), 4), 4, false);
        check (d.settled && d.channel == std::array<int, 4> { { 0, 2, 1, 3 } } && d.source == "iXML track names", "iXML track names: Print_L, Print C ...", 0.0);
    }

    // ADM (BW64): a Dolby room-centric bed in axml, a common-definition centre, an object
    {
        const std::string axml = "<ebuCoreMain><audioFormatExtended>"
            "<audioChannelFormat audioChannelFormatID=\"AC_00011001\" audioChannelFormatName=\"RoomCentricLeft\" typeLabel=\"0001\"><audioBlockFormat><speakerLabel>RC_L</speakerLabel></audioBlockFormat></audioChannelFormat>"
            "<audioChannelFormat audioChannelFormatID=\"AC_00011002\" audioChannelFormatName=\"RoomCentricRight\" typeLabel=\"0001\"><audioBlockFormat><speakerLabel>RC_R</speakerLabel></audioBlockFormat></audioChannelFormat>"
            "<audioChannelFormat audioChannelFormatID=\"AC_00011004\" audioChannelFormatName=\"RoomCentricLFE\" typeLabel=\"0001\"></audioChannelFormat>"
            "<audioChannelFormat audioChannelFormatID=\"AC_00031001\" audioChannelFormatName=\"Object 1\" typeLabel=\"0003\"></audioChannelFormat>"
            "</audioFormatExtended></ebuCoreMain>";
        const std::string bytes = riff (fmt (5, 0, false) + chunk ("axml", axml)
                                        + chna ({ "AT_00011001_01", "AT_00011002_01", "AT_00010003_01", "AT_00011004_01", "AT_00031001_01" }) + data, "BW64");
        const auto found = read (bytes, 5);
        const auto d = ChannelMetadata::decide (found, 5, false);
        check (d.settled && d.channel == std::array<int, 4> { { 0, 2, 1, 3 } } && ! found.empty() && found.front().roles[4] == 4,
               "ADM: bed by speakerLabel and name, centre by the BS.2094 common definition, an object left out", 0.0);
    }

    // RF64: the data size in ds64, the iXML after the data
    {
        std::string ds64;
        put32 (ds64, 0); put32 (ds64, 0); put32 (ds64, 180); put32 (ds64, 0); put32 (ds64, 10); put32 (ds64, 0); put32 (ds64, 0);
        std::string big = "data"; put32 (big, 0xFFFFFFFFul); big += std::string (180, '\0');
        const auto d = ChannelMetadata::decide (read (riff (chunk ("ds64", ds64) + fmt (6, 0, false) + big + ixml ({ "L", "R", "C", "LFE", "Ls", "Rs" }), "RF64"), 6), 6, false);
        check (d.settled && d.channel == std::array<int, 4> { { 0, 2, 1, 3 } }, "RF64: the iXML after a data chunk sized in ds64 is found", 0.0);
    }

    // Names
    const std::pair<const char*, int> names[] = { { "L", 0 }, { "Left", 0 }, { "M+030", 0 }, { "urn:itu:bs:2051:0:speaker:M-030", 2 }, { "Centre", 1 },
                                                  { "M+000", 1 }, { "LFE1", 3 }, { "RoomCentricLFE", 3 }, { "Left Surround", 4 }, { "Ls", 4 },
                                                  { "M+110", 4 }, { "LFE2", 4 }, { "Kick", -1 }, { "Dialog C", 1 } };
    bool allNames = true;
    for (const auto& n : names)
        if (ChannelMetadata::roleOf (n.first) != n.second)
        {
            allNames = false;
            std::printf ("  %s -> %d (expected %d)\n", n.first, ChannelMetadata::roleOf (n.first), n.second);
        }
    check (allNames, "channel names and BS.2051 labels read as L, C, R, LFE or another speaker", 0.0);
}

// ---------------------------------------------------------------------------
// The ear: the loudness model of Moore et al. 2016 / 2018 (core/MooreLoudness)
static void testMooreLoudness()
{
    std::printf ("the ear (Moore et al. 2016 / 2018, partial loudness Moore et al. 1997)\n");
    using namespace MooreLoudness;
    const auto tone = [] (double hz, double db) { return dioticLoudness (instantaneous ({ { hz, db } }, false)); };

    // The constant of the model: a 1 kHz frontal tone at 40 dB SPL is 1 sone (Moore et al. 2016)
    check (std::abs (tone (1000.0, 40.0) - 1.0) < 0.01, "1 kHz at 40 dB SPL, frontal, both ears: 1 sone", tone (1000.0, 40.0));

    // Absolute threshold: tones at the ISO 226:2023 threshold read close to the loudness at threshold
    // (Moore 2014: 0.003 sone, about 2 phon); equal loudness at 40 phon measured, as the model gives it
    double worstThreshold = 0.0, low40 = 1e9, high40 = -1e9;
    for (double hz : { 31.5, 40.0, 50.0, 63.0, 80.0, 100.0, 125.0 })
    {
        worstThreshold = std::max (worstThreshold, std::abs (phonOf (tone (hz, PlaybackSimulator::hearingThresholdDb (hz))) - 2.0));
        const double p40 = phonOf (tone (hz, PlaybackSimulator::iso226Spl (hz, 40.0)));
        low40 = std::min (low40, p40);
        high40 = std::max (high40, p40);
    }
    std::printf ("  ISO 226:2023 threshold, 31.5-125 Hz: within %.1f phon of 2 phon; the 40-phon contour reads %.1f to %.1f phon\n",
                 worstThreshold, low40, high40);
    check (worstThreshold < 2.5, "tones at the ISO 226 threshold read the loudness at threshold (2 phon) within 2.5 phon", worstThreshold);
    check (low40 > 42.0 && high40 < 47.0, "the 40-phon contour reads 42 to 47 phon in the bass (the model's own deviation, documented)", high40);

    // Partial loudness: with no background it is the loudness; under a much stronger background, far less
    const std::vector<Component> alone { { 50.0, 70.0 } }, quietUnderLoud { { 50.0, 60.0 }, { 55.0, 80.0 } }, loudOnly { { 55.0, 80.0 } };
    const double inQuiet = partialLoudness (alone, {}, false), full = dioticLoudness (instantaneous (alone, false));
    check (std::abs (inQuiet - full) < 1e-6 * (full + 1.0), "partial loudness with no background is the loudness", inQuiet);
    const double masked = partialLoudness (quietUnderLoud, loudOnly, false);
    std::printf ("  50 Hz at 60 dB: alone %.3f sone; under 55 Hz at 80 dB, partial loudness %.4f sone\n",
                 dioticLoudness (instantaneous ({ { 50.0, 60.0 } }, false)), masked);
    check (masked < 0.2 * dioticLoudness (instantaneous ({ { 50.0, 60.0 } }, false)), "a tone 20 dB under a neighbour in the same filter is mostly masked", masked);

    // Time: the long-term loudness rises in about 0.1 s and falls in about 0.75 s
    Ear ear;
    const auto on = instantaneous ({ { 1000.0, 60.0 } }, false);
    Pattern off {};
    for (int i = 0; i < 100; ++i) ear.step (on, 0.01);
    const double steady = ear.longTerm;
    for (int i = 0; i < 30; ++i) ear.step (off, 0.01);
    const double after300 = ear.longTerm;
    std::printf ("  long-term loudness: %.2f sone steady, %.2f sone 0.3 s after the sound stops\n", steady, after300);
    check (after300 > 0.55 * steady && after300 < 0.8 * steady, "a 300 ms hole lowers the long-term loudness by a third at most (release 751 ms)", after300 / steady);

    // The excitation as a linear map (the subwoofer off its level): read with the intensities it was
    // shaped on, it gives the excitation itself; 1 dB more everywhere, 1 dB more excitation
    std::vector<Component> bass;
    for (double hz = 20.0; hz <= 120.0; hz += 1.25)
        bass.push_back ({ hz, 70.0 - 0.2 * (hz - 20.0) + 6.0 * std::sin (hz / 7.0) });
    const auto map = excitationMap (bass, true, bassHighestFilterHz);
    std::vector<double> intensity, louder;
    for (const auto& c : bass)
    {
        intensity.push_back (std::pow (10.0, c.levelDb / 10.0));
        louder.push_back (std::pow (10.0, (c.levelDb + 1.0) / 10.0));
    }
    const auto direct = excitationOf (bass, true, bassHighestFilterHz), mapped = excitationFrom (map, intensity), up = excitationFrom (map, louder);
    double worstMap = 0.0, worstShift = 0.0;
    for (int k = 0; k < map.filters; ++k)
        if (direct[(size_t) k] > 0.0)
        {
            worstMap = std::max (worstMap, std::abs (mapped[(size_t) k] - direct[(size_t) k]));
            worstShift = std::max (worstShift, std::abs (up[(size_t) k] - mapped[(size_t) k] - 1.0));
        }
    std::printf ("  excitation map: %.3f dB from the direct excitation at most, a 1 dB change read within %.3f dB\n", worstMap, worstShift);
    check (worstMap < 0.05, "the excitation map, read with its own intensities, is the excitation (within 0.05 dB)", worstMap);
    check (worstShift < 1e-9, "the map is linear: every component 1 dB up, every filter 1 dB up", worstShift);
}

// ---------------------------------------------------------------------------
// Which channel is which, from what each one carries (core/ChannelGuess)
static void testChannelGuess()
{
    std::printf ("channel order from the content\n");
    // Six channels in an unusual order: ch. 1 Ls, 2 C, 3 LFE, 4 R, 5 L, 6 Rs
    const int n = 6, frames = 48000 * 8;
    std::mt19937 rng (7);
    std::normal_distribution<double> d (0.0, 0.1);
    std::vector<float> x ((size_t) n * frames);
    double low = 0.0, low2 = 0.0, low3 = 0.0, low4 = 0.0;
    const double a = 1.0 - std::exp (-2.0 * 3.14159265358979 * 80.0 / 48000.0);

    for (int i = 0; i < frames; ++i)
    {
        const double common = d (rng), sideL = d (rng), sideR = d (rng), centre = d (rng), sl = d (rng), sr = d (rng), sub = d (rng);
        low += a * (sub - low); low2 += a * (low - low2); low3 += a * (low2 - low3); low4 += a * (low3 - low4);
        float* f = &x[(size_t) i * n];
        f[0] = (float) (0.5 * sl);
        f[1] = (float) (0.6 * common + 0.8 * centre);
        f[2] = (float) (20.0 * low4);
        f[3] = (float) (0.8 * common + 0.5 * sideR);
        f[4] = (float) (0.8 * common + 0.5 * sideL);
        f[5] = (float) (0.5 * sr);
    }

    ChannelGuess g (n, 48000.0);
    g.add (x.data(), frames);
    const auto r = g.result (false);
    std::printf ("  %s\n", r.why.c_str());
    const bool pair = (r.proposal[0] == 4 && r.proposal[2] == 3) || (r.proposal[0] == 3 && r.proposal[2] == 4);
    check (r.confident && r.proposal[3] == 2 && pair && r.proposal[1] == 1, "LFE, the L / R pair and C found from the content, in any order", 0.0);
    check (ChannelGuess::agrees (r, { { 4, 1, 3, 2 } }) && ! ChannelGuess::agrees (r, { { 0, 2, 1, 3 } }),
           "a declaration that puts the LFE elsewhere disagrees with the content", 0.0);
}

int main()
{
    testFilterDesign();
    testLevels();
    testAliasing();
    testPhaseRelations();
    testLevelBalanceAndPartial();
    testChanceLevel();
    testBlockSizeIndependence();
    testLowLevelAndLowFrequency();
    testTransients();
    testRunner();
    testRooms();
    testSignals();
    testPlaybackChains();
    testInertiaAndAutoReset();
    testTimecodeAndLog();
    testOfflineReel();
    testVerdict();
    testConformance();
    testRateChange();
    testTimeDomainReference();
    testCalibrationAndIso226();
    testZwicker();
    testSmallSystems();
    testDeliverables();
    testStageAlignment();
    testChannelMetadata();
    testNoLfe();
    testMooreLoudness();
    testChannelGuess();

    std::printf ("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
