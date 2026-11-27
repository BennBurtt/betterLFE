#include "OfflineAnalysis.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace subguard
{

namespace
{
    std::string number (double v, int decimals, bool sign = false)
    {
        char text[32];
        std::snprintf (text, sizeof (text), sign ? "%+.*f" : "%.*f", decimals, v);
        return text;
    }

    std::string escape (const std::string& s)
    {
        std::string out;

        for (char c : s)
        {
            switch (c)
            {
                case '<':   out += "&lt;"; break;
                case '>':   out += "&gt;"; break;
                case '&':   out += "&amp;"; break;
                case '"':   out += "&quot;"; break;
                default:    out += c; break;
            }
        }

        return out;
    }

    std::string duration (double seconds)
    {
        const long long s = (long long) std::llround (std::max (0.0, seconds));
        char text[32];

        if (s >= 3600)
            std::snprintf (text, sizeof (text), "%lld:%02lld:%02lld", s / 3600, (s / 60) % 60, s % 60);
        else
            std::snprintf (text, sizeof (text), "%lld:%02lld", s / 60, s % 60);

        return text;
    }

    const char* scoreClass (double score)
    {
        return score >= 75.0 ? "good" : score >= 50.0 ? "fair" : "bad";
    }
}

ReelReport OfflineAnalyzer::analyse (const std::string& name, double sampleRate, double startSeconds, long long totalFrames,
                                     const Pull& pull, const ReelSettings& settings, const std::function<bool (double)>& progress)
{
    ReelReport r;
    r.name = name;
    r.sampleRate = sampleRate;
    r.startSeconds = startSeconds;

    AnalysisRunner runner (sampleRate, settings.windowSeconds);
    auto engineSettings = settings.engine;
    engineSettings.lfeGainDb = settings.lfeGainDb;
    runner.setSettings (engineSettings);
    runner.setTransientSettings (settings.transients);

    PlaybackSimulator sim;
    sim.tuning = settings.tuning;

    AlertTracker alerts;
    EventLog log;
    log.rules = settings.rules;
    Snapshot snap;

    // Until the averages hold enough of the signal: the correlation's time constant, and twice the score's
    const double warmup = settings.warmupSeconds >= 0.0 ? settings.warmupSeconds
                                                        : std::max (settings.engine.tauCorrelation, 2.0 * settings.engine.tauSimulation);
    const long long evalFrames = std::max (1LL, (long long) std::llround (settings.evaluateSeconds * sampleRate));
    const double evalSeconds = (double) evalFrames / sampleRate;
    constexpr int block = 8192;
    std::vector<float> buffer ((size_t) block * numChannels);
    long long done = 0, sinceEval = 0, sinceProgress = 0;
    std::vector<double> scores;
    double scoreSum = 0.0, shareSum = 0.0, interactionSum = 0.0, dependenceSum = 0.0, levelSum = 0.0;
    std::array<double, 4> channelBass {};       // mean square of L, C, R, LFE in 20-120 Hz, as recorded, over the bass time
    double channelBassSeconds = 0.0;

    const auto whyOf = [] (const Translation& t)
    {
        ReelReport::Why w;
        w.robustness = t.robustness;
        w.interaction = t.interaction;
        w.dependence = t.dependence;
        w.levelDependence = t.levelDependence;
        w.lfeShare = t.lfeShare;
        w.downmixChangeDb = t.downmixChangeDb;
        w.levelMeanDb = t.levelMeanDb;

        if (t.worstChain >= 0 && (size_t) t.worstChain < t.chains.size() && t.interaction > 0.0)
        {
            const auto& c = t.chains[(size_t) t.worstChain];
            w.system = c.name;

            for (int b = 0; b < ChainResult::numBands; ++b)
                if (w.band < 0 || std::abs (c.bandChangeDb[(size_t) b]) > std::abs (w.changeDb))
                {
                    w.band = b;
                    w.changeDb = c.bandChangeDb[(size_t) b];
                }
        }

        return w;
    };
    Verdict verdict (evalSeconds);

    // The short-term ceiling (EBU R 128 s1): the same systems, 5 dB as the tolerance
    PlaybackSimulator ceilingSim;
    ceilingSim.tuning = settings.tuning;
    ceilingSim.tuning.toleranceDb[(size_t) settings.level] = Verdict::maxShortTermDb;
    double ceilingScore = 100.0, ceilingAt = -1.0, overCeiling = 0.0;

    const auto evaluate = [&]
    {
        if (! runner.take (snap))
            return;

        alerts.update (snap.analysis, settings.alert, evalSeconds);
        auto t = sim.compute (snap.analysis, settings.level, settings.lfeGainDb);

        const double now = startSeconds + (double) done / sampleRate;

        if ((double) done / sampleRate < warmup)
            return;

        log.observe (now, evalSeconds, EventLog::observation (alerts, t, snap.events));
        verdict.add (t.robustness, t.hasBass, t.bassHeard, t.bassSplDb);
        r.integratedBass.add (snap.analysis, t, evalSeconds);

        if (t.hasBass && t.bassHeard >= Verdict::heardGate && t.robustness < Verdict::passScore)
        {
            const auto overCap = ceilingSim.compute (snap.analysis, settings.level, settings.lfeGainDb);

            if (overCap.robustness < Verdict::passScore)
                overCeiling += evalSeconds;

            if (overCap.robustness < ceilingScore)
            {
                ceilingScore = overCap.robustness;
                ceilingAt = now;
                r.ceilingWhy = whyOf (overCap);
            }
        }

        const auto second = (size_t) ((double) done / sampleRate);

        if (r.timeline.size() <= second)
        {
            r.timeline.resize (second + 1, -1.0f);
            r.timelineWhy.resize (second + 1);
        }

        if (! t.hasBass)
            return;

        r.bassSeconds += evalSeconds;
        scoreSum += t.robustness * evalSeconds;

        // Each channel's bass as recorded (the matrix is at unity gain), RMS over 20-120 Hz
        {
            const auto& m = snap.analysis.matrix;
            const auto& grid = snap.analysis.grid;
            std::array<double, 4> sum {};
            double weight = 0.0;

            for (size_t g = 0; g < grid.size() && g < m.pLfe.size(); ++g)
                if (grid[g] >= 20.0 && grid[g] < 120.0)
                {
                    sum[0] += grid[g] * m.pL[g];
                    sum[1] += grid[g] * m.pC[g];
                    sum[2] += grid[g] * m.pR[g];
                    sum[3] += grid[g] * m.pLfe[g];
                    weight += grid[g];
                }

            if (weight > 0.0)
            {
                for (size_t c = 0; c < 4; ++c)
                    channelBass[c] += evalSeconds * sum[c] / weight * 100.0 * snap.analysis.windowSeconds / 3.0;     // Hann window, 100 Hz wide

                channelBassSeconds += evalSeconds;
            }
        }
        interactionSum += t.interaction * evalSeconds;
        dependenceSum += t.dependence * evalSeconds;
        levelSum += t.levelDependence * evalSeconds;
        const auto why = whyOf (t);

        if (! why.system.empty())
        {
            auto it = std::find_if (r.systems.begin(), r.systems.end(), [&why] (const ReelReport::SystemShare& s) { return s.name == why.system; });

            if (it == r.systems.end())
            {
                r.systems.push_back ({ why.system, 0.0, 0.0, -1 });
                it = r.systems.end() - 1;
            }

            it->seconds += evalSeconds;

            if (std::abs (why.changeDb) > std::abs (it->worstChangeDb))
            {
                it->worstChangeDb = why.changeDb;
                it->band = why.band;
            }
        }
        shareSum += t.lfeShare * evalSeconds;
        scores.push_back (t.robustness);
        r.robustnessMin = std::min (r.robustnessMin, t.robustness);
        r.secondsUnder50 += t.robustness < 50.0 ? evalSeconds : 0.0;
        r.secondsUnder75 += t.robustness < 75.0 ? evalSeconds : 0.0;
        r.secondsLfeOverScreen += t.lfeBalanceDb > settings.rules.lfeOverScreenDb ? evalSeconds : 0.0;

        if (t.antiphaseWorstDb < r.antiphaseWorstDb)
        {
            r.antiphaseWorstDb = t.antiphaseWorstDb;
            r.antiphaseWorstAt = now;
        }

        for (size_t c = 0; c < 3; ++c)
            r.alertSeconds[c] += alerts.alertNow[c] >= settings.rules.alertOn ? evalSeconds : 0.0;

        auto& slot = r.timeline[second];

        if (slot < 0.0f || (float) t.robustness < slot)
        {
            slot = (float) t.robustness;
            r.timelineWhy[second] = why;
        }
    };

    for (;;)
    {
        const int got = pull (buffer.data(), block);

        if (got <= 0)
            break;

        const float* p = buffer.data();
        int left = got;

        while (left > 0)
        {
            const int n = (int) std::min ((long long) left, evalFrames - sinceEval);
            runner.feed (p, n);
            p += (size_t) n * numChannels;
            left -= n;
            done += n;
            sinceEval += n;

            if (sinceEval >= evalFrames)
            {
                sinceEval = 0;
                evaluate();
            }
        }

        sinceProgress += got;

        if (progress && sinceProgress >= (long long) sampleRate)
        {
            sinceProgress = 0;

            if (! progress (totalFrames > 0 ? std::min (1.0, (double) done / (double) totalFrames) : 0.0))
            {
                r.cancelled = true;
                break;
            }
        }
    }

    log.flush();
    r.durationSeconds = (double) done / sampleRate;
    r.shortTermStats = verdict.result();
    r.shortTerm = verdict.shortTerm();
    r.tuning = settings.tuning;
    r.level = settings.level;
    r.lfeGainDb = settings.lfeGainDb;
    r.verdict = judge (r.integratedBass, settings.tuning, settings.level, settings.lfeGainDb, r.integrated, &r.integratedBands);
    r.verdict.belowSeconds = r.shortTermStats.belowSeconds;
    r.verdict.integratedPass = r.verdict.pass;
    r.verdict.ceilingScore = ceilingScore;
    r.verdict.ceilingAt = ceilingAt;
    r.verdict.overCeilingSeconds = overCeiling;
    r.verdict.ceilingPass = overCeiling <= 0.0;
    r.verdict.pass = r.verdict.integratedPass && r.verdict.ceilingPass;
    r.verdictBlockSeconds = evalSeconds;
    r.verdictLevel = settings.level == PlaybackSimulator::Level::soft ? "Soft" : settings.level == PlaybackSimulator::Level::medium ? "Medium" : "Strong";
    r.events = log.events();

    for (const auto& e : r.events)
        r.lfeTimingEvents += e.kind == EventKind::lfeTiming ? 1 : 0;

    if (r.bassSeconds > 0.0)
    {
        r.robustnessMean = scoreSum / r.bassSeconds;
        r.meanInteraction = interactionSum / r.bassSeconds;
        r.meanDependence = dependenceSum / r.bassSeconds;
        r.meanLevelDependence = levelSum / r.bassSeconds;
        std::sort (r.systems.begin(), r.systems.end(), [] (const ReelReport::SystemShare& a, const ReelReport::SystemShare& b) { return a.seconds > b.seconds; });
        r.lfeShareMean = shareSum / r.bassSeconds;
        std::sort (scores.begin(), scores.end());
        r.robustnessP10 = scores[(size_t) (0.1 * (double) (scores.size() - 1))];
    }

    // The passages where the bass leaves the tolerance (score under 100 once rounded): runs of
    // seconds, gaps of 2 s or less bridged. The most costly first (lost points x duration), at
    // most ten, then put back in time order. Each keeps the reasons at its lowest second.
    {
        struct Run { size_t first, last, lowest; double cost; };
        std::vector<Run> runs;

        for (size_t i = 0; i < r.timeline.size(); ++i)
        {
            const float v = r.timeline[i];

            if (v < 0.0f || v >= (float) Verdict::passScore)
                continue;

            if (! runs.empty() && i - runs.back().last <= 3)
            {
                auto& run = runs.back();
                run.last = i;
                run.lowest = v < r.timeline[run.lowest] ? i : run.lowest;
                run.cost += 100.0 - v;
            }
            else
            {
                runs.push_back ({ i, i, i, 100.0 - v });
            }
        }

        std::sort (runs.begin(), runs.end(), [] (const Run& x, const Run& y) { return x.cost > y.cost; });

        r.passagesTotal = runs.size();

        if (runs.size() > 10)
            runs.resize (10);

        std::sort (runs.begin(), runs.end(), [] (const Run& x, const Run& y) { return x.first < y.first; });

        for (const auto& run : runs)
            r.worst.push_back ({ startSeconds + (double) run.first, (double) r.timeline[run.lowest], r.timelineWhy[run.lowest],
                                 startSeconds + (double) run.last + 1.0 });
    }

    // Each analysed channel's bass, 20-120 Hz, over the bass time: an assignment of the channels
    // that leaves the screen silent shows here first
    for (size_t c = 0; c < 4; ++c)
        r.channelBassDbfs[c] = channelBassSeconds > 0.0 ? 10.0 * std::log10 (channelBass[c] / channelBassSeconds + 1e-30) : -300.0;

    if (progress)
        progress (1.0);

    return r;
}

//==============================================================================
Verdict::Result OfflineAnalyzer::judge (const IntegratedBass& blocks, const PlaybackSimulator::Tuning& tuning, PlaybackSimulator::Level level,
                                         double lfeGainDb, Translation& integrated, std::array<ReelReport::Band, ChainResult::numBands>* bands)
{
    Verdict::Result v;
    Analysis a;
    double gateDb = 0.0, seconds = 0.0;
    integrated = Translation();

    if (! blocks.integrated (a, gateDb, seconds))
        return v;

    PlaybackSimulator sim;
    sim.tuning = tuning;
    integrated = sim.compute (a, level, lfeGainDb);

    // Each band's screen and LFE (as heard), as levels at the listening level (as the simulator's bands)
    if (bands != nullptr)
        for (int b = 0; b < ChainResult::numBands; ++b)
        {
            double screen = 0.0, lfe = 0.0, weight = 0.0;

            for (size_t g = 0; g < a.grid.size(); ++g)
                if (a.grid[g] >= PlaybackSimulator::bandLimits[b] && a.grid[g] < PlaybackSimulator::bandLimits[b + 1])
                {
                    screen += a.grid[g] * a.matrix.pF[g];
                    lfe += a.grid[g] * a.matrix.pLfe[g] * std::pow (10.0, lfeGainDb / 10.0);
                    weight += a.grid[g];
                }

            const auto spl = [&] (double sum)
            {
                const double rms = (weight > 0.0 ? sum / weight : 0.0) * (PlaybackSimulator::bandLimits[b + 1] - PlaybackSimulator::bandLimits[b])
                                   * a.windowSeconds / 3.0;
                return tuning.listeningLevelDbC + 10.0 * std::log10 (rms + 1e-30) - PlaybackSimulator::referenceDbfs;
            };

            (*bands)[(size_t) b] = { spl (screen), spl (lfe) };
        }
    v.hasBass = integrated.hasBass;
    v.score = integrated.robustness;
    v.pass = ! v.hasBass || integrated.robustness >= Verdict::passScore;
    v.gateDb = gateDb;
    v.gatedSeconds = seconds;
    return v;
}

Verdict::Result OfflineAnalyzer::programmeVerdict (const std::vector<ReelReport>& reels, Translation* integrated,
                                                   std::array<ReelReport::Band, ChainResult::numBands>* bands)
{
    IntegratedBass all;
    std::vector<Verdict::ShortTerm> shortTerm;
    double block = 0.1;

    for (const auto& r : reels)
    {
        all.merge (r.integratedBass);
        shortTerm.insert (shortTerm.end(), r.shortTerm.begin(), r.shortTerm.end());
        block = r.verdictBlockSeconds;
    }

    Translation t;
    auto v = reels.empty() ? Verdict::Result() : judge (all, reels.front().tuning, reels.front().level, reels.front().lfeGainDb, t, bands);
    v.belowSeconds = Verdict::evaluate (shortTerm, block).belowSeconds;
    v.integratedPass = v.pass;

    for (const auto& r : reels)
    {
        v.overCeilingSeconds += r.verdict.overCeilingSeconds;

        if (r.verdict.ceilingScore < v.ceilingScore)
        {
            v.ceilingScore = r.verdict.ceilingScore;
            v.ceilingAt = r.verdict.ceilingAt;
        }
    }

    v.ceilingPass = v.overCeilingSeconds <= 0.0;
    v.pass = v.integratedPass && v.ceilingPass;

    if (integrated != nullptr)
        *integrated = t;

    return v;
}

std::string OfflineAnalyzer::htmlReport (const std::vector<ReelReport>& reels, FrameRate rate, const std::string& title, bool french)
{
    const auto T = [french] (const char* en, const char* fr) { return std::string (french ? fr : en); };
    const auto tc = [rate] (double s) { return Timecode::labelOfSeconds (s, rate); };

    std::string h;
    h += "<!doctype html><html lang=\"" + T ("en", "fr") + "\"><head><meta charset=\"utf-8\"><title>" + escape (title) + "</title><style>"
         "body{font-family:-apple-system,Helvetica,Arial,sans-serif;color:#1d1d1f;margin:28px;max-width:1100px}"
         "h1{font-size:22px;margin:0 0 4px}h2{font-size:17px;margin:28px 0 6px;border-bottom:1px solid #ccc;padding-bottom:4px}"
         "p.note{color:#555;font-size:12px;margin:2px 0 10px}table{border-collapse:collapse;font-size:12.5px;margin:6px 0 10px}"
         "th,td{border-bottom:1px solid #e3e3e3;padding:4px 8px;text-align:left;vertical-align:top}th{background:#f4f4f6;font-weight:600}"
         "td.n{text-align:right;font-variant-numeric:tabular-nums}.good{color:#1f7a3a;font-weight:600}.fair{color:#a86a00;font-weight:600}"
         ".bad{color:#c4271b;font-weight:600}.pass{color:#1f7a3a}.fail{color:#c4271b;font-weight:600}svg{display:block;margin:4px 0 8px}"
         "@media print{body{margin:10mm}h2{page-break-before:auto}}</style></head><body>";
    h += "<h1>" + escape (title) + "</h1>";
    h += "<p class=\"note\">" + T ("Bass robustness: 100 = the bass holds on every playback system; under 50 it does not. "
                                   "Timecode ", "Robustesse du grave : 100 = le grave tient sur tous les systèmes de lecture ; sous 50, il ne tient pas. "
                                   "Timecode ") + Timecode::name (rate) + ".</p>";

    // A playback system's name, in the report's language
    const auto systemName = [french] (std::string name)
    {
        if (! french)
            return name;

        const std::pair<const char*, const char*> words[] = {
            { "cinema, sub high-passed at 25 Hz", "cinéma, sub coupé sous 25 Hz" }, { "cinema", "cinéma" }, { "sub in place", "sub en place" },
            { "inverted", "inversé" }, { "bass managed", "bass management" }, { "encoder filter", "filtre d'encodeur" },
            { "stereo downmix without LFE", "repli stéréo sans LFE" } };

        for (const auto& w : words)
            for (size_t at = name.find (w.first); at != std::string::npos; at = name.find (w.first, at + std::strlen (w.second)))
                name.replace (at, std::strlen (w.first), w.second);

        return name;
    };

    // Why a score: its factors, the system behind it, the band, the LFE's share
    const char* bandNames[] = { "20-30 Hz", "30-60 Hz", "60-90 Hz", "90-120 Hz" };
    const auto explain = [&T, &bandNames, &systemName] (const ReelReport::Why& w)
    {
        std::vector<std::string> parts;

        if (w.interaction >= 0.02)
            parts.push_back (T ("LFE and screen interfere: worst on ", "LFE et écran interfèrent : pire sur ") + systemName (w.system)
                             + (w.band >= 0 ? ", " + number (w.changeDb, 1) + T (" dB at ", " dB à ") + bandNames[w.band] : std::string())
                             + " (" + T ("costs ", "coûte ") + number (100.0 * w.interaction, 0) + " %)");

        if (w.dependence >= 0.02)
            parts.push_back (T ("bass leans on the LFE: it carries ", "le grave repose sur le LFE : il en porte ") + number (100.0 * w.lfeShare, 0)
                             + T (" %; a fold-down without it loses ", " % ; un repli sans lui perd ") + number (std::max (0.0, -w.downmixChangeDb), 1)
                             + " dB (" + T ("costs ", "coûte ") + number (100.0 * w.dependence, 0) + " %)");

        if (w.levelDependence >= 0.02)
            parts.push_back (T ("a subwoofer 1 to 3 dB off its level moves the bass by ", "un sub décalé de 1 à 3 dB déplace le grave de ")
                             + number (w.levelMeanDb, 1) + T (" dB on average", " dB en moyenne") + " (" + T ("costs ", "coûte ")
                             + number (100.0 * w.levelDependence, 0) + " %)");

        if (parts.empty())
            return T ("within the tolerance on every system", "dans la tolérance sur tous les systèmes");

        std::string text;

        for (const auto& p : parts)
            text += (text.empty() ? "" : "; ") + p;

        return text;
    };

    // The factor that costs the most over a reel, and the system behind the interaction
    const auto mainCause = [&T, &systemName] (const ReelReport& r)
    {
        const double i = r.meanInteraction, d = r.meanDependence, l = r.meanLevelDependence;

        if (std::max ({ i, d, l }) < 0.02)
            return T ("none", "aucune");

        if (i >= d && i >= l)
            return T ("interference", "interférence") + (r.systems.empty() ? std::string() : " (" + escape (systemName (r.systems.front().name)) + ")");

        return d >= l ? T ("bass leans on the LFE", "grave dans le LFE") : T ("subwoofer level", "niveau du sub");
    };

    // The verdict, built as the loudness standards build theirs
    const auto verdictCell = [&T] (const Verdict::Result& v)
    {
        if (! v.hasBass)
            return "<td>" + T ("no bass to judge", "pas de grave à juger") + "</td>";

        std::string why;

        if (! v.integratedPass)
            why += T ("integrated out of tolerance", "intégré hors tolérance");

        if (! v.ceilingPass)
            why += (why.empty() ? "" : ", ") + T ("ceiling exceeded ", "plafond dépassé ") + duration (v.overCeilingSeconds);

        return std::string ("<td class=\"") + (v.pass ? "pass" : "fail") + "\">" + (v.pass ? T ("PASS", "RÉUSSI") : T ("FAIL", "ÉCHOUÉ")) + " ("
               + T ("integrated ", "intégré ") + number (v.score, 0) + (why.empty() ? std::string() : "; " + why) + ")</td>";
    };

    // The integrated result in detail: the factors, then band by band what the screen and the LFE
    // carry and what each playback system does, against the tolerance
    const auto integratedDetail = [&] (const Translation& t, const std::array<ReelReport::Band, ChainResult::numBands>& bands, double tolerance)
    {
        std::string d;

        if (! t.hasBass)
            return d;

        const auto cost = [] (double x) { return number (100.0 * x, 0) + " %"; };
        const auto out = [tolerance] (double db) { return std::abs (db) > tolerance + 1e-9; };
        const auto cell = [&] (double db)
        {
            return std::string ("<td class=\"n") + (out (db) ? " bad" : "") + "\">" + number (db, 1, true) + "</td>";
        };

        d += "<table><tr><th>" + T ("Integrated score", "Score intégré") + "</th><th class=\"n\">" + number (t.robustness, 0)
             + "</th><th>" + T ("= 100 x (1 - interference) x (1 - LFE dependence) x (1 - level dependence)",
                                "= 100 x (1 - interférence) x (1 - dépendance au LFE) x (1 - dépendance au niveau)") + "</th></tr>";
        d += "<tr><td>" + T ("Interference on the worst system", "Interférence sur le pire système") + "</td><td class=\"n\">" + cost (t.interaction) + "</td><td>"
             + (t.worstChain >= 0 && t.interaction > 0.0 ? escape (systemName (t.chains[(size_t) t.worstChain].name)) : std::string ("-")) + "</td></tr>";
        d += "<tr><td>" + T ("Dependence on the LFE", "Dépendance au LFE") + "</td><td class=\"n\">" + cost (t.dependence) + "</td><td>"
             + T ("the LFE carries ", "le LFE porte ") + number (100.0 * t.lfeShare, 0) + T (" % of the bass; the fold-down without it: ", " % du grave ; le repli sans lui : ")
             + number (t.downmixChangeDb, 1, true) + " dB</td></tr>";
        d += "<tr><td>" + T ("Dependence on the subwoofer level (1 to 3 dB off)", "Dépendance au niveau du sub (1 à 3 dB d'écart)") + "</td><td class=\"n\">"
             + cost (t.levelDependence) + "</td><td>" + T ("mean change ", "écart moyen ") + number (t.levelMeanDb, 1) + T (" dB, largest ", " dB, plus grand ")
             + number (t.levelDeviationDb, 1, true) + " dB</td></tr></table>";

        // Band by band
        d += "<table><tr><th>" + T ("Band", "Bande") + "</th><th>" + T ("Bass (dB SPL)", "Grave (dB SPL)") + "</th><th>" + T ("Heard by", "Entendu par")
             + "</th><th>" + T ("dB per doubling", "dB par doublement") + "</th><th>" + T ("Screen L+C+R", "Écran L+C+R") + "</th><th>"
             + T ("LFE as heard", "LFE à l'écoute") + "</th><th>" + T ("Fold-down without LFE", "Repli sans LFE") + "</th><th>"
             + T ("Worst system here", "Pire système ici") + "</th></tr>";

        for (int b = 0; b < ChainResult::numBands; ++b)
        {
            const ChainResult* stereo = nullptr;
            const ChainResult* worst = nullptr;

            for (const auto& c : t.chains)
            {
                if (c.kind == ChainResult::Kind::stereo)
                    stereo = &c;
                else if ((c.kind == ChainResult::Kind::cinema || c.kind == ChainResult::Kind::bassManaged)
                         && (worst == nullptr || std::abs (c.bandChangeDb[(size_t) b]) > std::abs (worst->bandChangeDb[(size_t) b])))
                    worst = &c;
            }

            const auto& band = bands[(size_t) b];
            d += "<tr><td>" + std::string (bandNames[b]) + "</td><td class=\"n\">" + number (t.bandSplDb[(size_t) b], 1) + "</td><td class=\"n\">"
                 + number (100.0 * t.bandAudible[(size_t) b], 0) + " %</td><td class=\"n\">" + number (t.bandDoublingDb[(size_t) b], 1) + "</td><td class=\"n\">"
                 + number (band.screenDb, 1) + "</td><td class=\"n\">" + number (band.lfeDb, 1) + "</td>"
                 + (stereo != nullptr ? cell (stereo->bandChangeDb[(size_t) b]) : std::string ("<td>-</td>"))
                 + "<td>" + (worst != nullptr ? escape (systemName (worst->name)) + ": " + number (worst->bandChangeDb[(size_t) b], 1, true) + " dB" : std::string ("-"))
                 + "</td></tr>";
        }

        d += "</table>";

        // Every system, band by band; in red what leaves the tolerance
        d += "<table><tr><th>" + T ("Playback system", "Système de lecture") + "</th>";

        for (const char* n : bandNames)
            d += "<th>" + std::string (n) + "</th>";

        d += "<th>" + T ("Cost", "Coût") + "</th></tr>";

        for (const auto& c : t.chains)
        {
            if (c.kind == ChainResult::Kind::other)
                continue;

            d += "<tr><td>" + escape (systemName (c.name)) + "</td>";

            for (int b = 0; b < ChainResult::numBands; ++b)
                d += cell (c.bandChangeDb[(size_t) b]);

            d += "<td class=\"n\">" + cost (c.penalty) + "</td></tr>";
        }

        d += "</table><p class=\"note\">" + T ("Changes against the mix as approved, in dB; in red, beyond the tolerance of ",
                                               "Écarts face au mix validé, en dB ; en rouge, au-delà de la tolérance de ")
             + number (tolerance, 1) + " dB. " + T ("A band costs nothing within the tolerance, then in proportion to what goes beyond it, "
                                                    "counted in doublings of loudness at its level, weighted by its share of the bass heard.",
                                                    "Une bande ne coûte rien dans la tolérance, puis en proportion de ce qui la dépasse, compté en "
                                                    "doublements de sonie à son niveau, pondéré par sa part du grave entendu.") + "</p>";
        return d;
    };

    if (! reels.empty())
    {
        Translation programmeIntegrated;
        std::array<ReelReport::Band, ChainResult::numBands> programmeBands;
        const auto programme = programmeVerdict (reels, &programmeIntegrated, &programmeBands);
        const double tolerance = reels.front().tuning.toleranceDb[(size_t) reels.front().level];
        h += "<table><tr><th>" + T ("Programme verdict", "Verdict du programme") + "</th>" + verdictCell (programme) + "<td>"
             + T ("tolerance ", "tolérance ") + reels.front().verdictLevel + " (" + number (tolerance, 0) + " dB), "
             + duration (programme.gatedSeconds) + T (" of bass integrated", " de grave intégré")
             + (programme.belowSeconds > 0.0 ? ", " + duration (programme.belowSeconds) + T (" out of tolerance short-term", " hors tolérance en court terme") : std::string())
             + "</td></tr></table>";
        h += "<p class=\"note\">" + T ("Verdict as EBU R 128 judges loudness, two criteria. Integrated (ITU-R BS.1770-5): the blocks whose bass the median "
                                        "listener hears (absolute gate, ISO 226), then those within 10 dB of their mean level (relative gate), integrated over "
                                        "the whole programme; the playback systems of a conforming 3.1 cinema worked out once on that integration, each within "
                                        "the tolerance (integrated score 100). Ceiling (as R 128 s1 caps short-term loudness at the target + 5 LU): no "
                                        "short-term value (3 s, EBU Tech 3341) changes by more than 5 dB on any of those systems.",
                                        "Verdict comme EBU R 128 juge la sonie, deux critères. Intégré (UIT-R BS.1770-5) : les blocs dont l'auditeur médian "
                                        "entend le grave (porte absolue, ISO 226), puis ceux à moins de 10 dB de leur niveau moyen (porte relative), intégrés "
                                        "sur tout le programme ; les systèmes de lecture d'un cinéma 3.1 conforme calculés une fois sur cette intégration, "
                                        "chacun dans la tolérance (score intégré 100). Plafond (comme R 128 s1 plafonne la sonie court terme à la cible "
                                        "+ 5 LU) : aucune valeur court terme (3 s, EBU Tech 3341) ne s'écarte de plus de 5 dB sur l'un de ces systèmes.")
             + "</p>";

        if (reels.size() > 1)
            h += "<h2>" + T ("Programme, integrated", "Programme, intégré") + "</h2>" + integratedDetail (programmeIntegrated, programmeBands, tolerance);
    }

    // Summary, one row a reel
    h += "<table><tr><th>" + T ("Reel", "Bobine") + "</th><th>" + T ("Verdict", "Verdict") + "</th><th>" + T ("Start", "Début") + "</th><th>" + T ("Length", "Durée") + "</th><th>"
         + T ("Bass", "Grave") + "</th><th>" + T ("Short-term mean", "Moyenne court terme") + "</th><th>" + T ("Short-term 10 %", "10 % court terme")
         + "</th><th>" + T ("Min", "Min") + "</th><th>" + T ("Under 50", "Sous 50") + "</th><th>" + T ("Main cause", "Cause principale") + "</th><th>"
         + T ("Bass in the LFE", "Grave dans le LFE")
         + "</th><th>" + T ("Phase Alert L / C / R", "Phase Alert L / C / R") + "</th><th>" + T ("LFE timing", "Calage LFE") + "</th><th>"
         + T ("Screen antiphase", "Antiphase écran") + "</th><th>" + T ("Checks", "Contrôles") + "</th></tr>";

    for (const auto& r : reels)
    {
        const int failed = (int) std::count_if (r.deliverables.begin(), r.deliverables.end(), [] (const DeliverableFinding& d) { return ! d.pass; });
        const bool bass = r.bassSeconds > 0.0;
        h += "<tr><td>" + escape (r.name) + (r.cancelled ? T (" (stopped)", " (arrêtée)") : "") + "</td>" + verdictCell (r.verdict) + "<td>" + tc (r.startSeconds) + "</td><td class=\"n\">"
             + duration (r.durationSeconds) + "</td><td class=\"n\">" + duration (r.bassSeconds) + "</td>";
        h += bass ? "<td class=\"n " + std::string (scoreClass (r.robustnessMean)) + "\">" + number (r.robustnessMean, 0) + "</td><td class=\"n "
                        + scoreClass (r.robustnessP10) + "\">" + number (r.robustnessP10, 0) + "</td><td class=\"n " + scoreClass (r.robustnessMin) + "\">"
                        + number (r.robustnessMin, 0) + "</td><td class=\"n\">" + duration (r.secondsUnder50) + "</td><td>" + mainCause (r)
                        + "</td><td class=\"n\">" + number (100.0 * r.lfeShareMean, 0) + " %</td>"
                  : "<td colspan=\"6\">" + T ("no bass", "pas de grave") + "</td>";
        h += "<td class=\"n\">" + duration (r.alertSeconds[0]) + " / " + duration (r.alertSeconds[1]) + " / " + duration (r.alertSeconds[2]) + "</td><td class=\"n\">"
             + std::to_string (r.lfeTimingEvents) + "</td><td class=\"n\">" + (r.antiphaseWorstDb < -0.05 ? number (r.antiphaseWorstDb, 1) + " dB" : "-")
             + "</td><td class=\"" + (failed > 0 ? "fail" : "pass") + "\">" + (r.deliverables.empty() ? "-" : failed > 0 ? std::to_string (failed) + T (" failed", " en défaut") : "OK")
             + "</td></tr>";
    }

    h += "</table>";

    // Each reel
    for (const auto& r : reels)
    {
        h += "<h2>" + escape (r.name) + "</h2><p class=\"note\">" + tc (r.startSeconds) + " - " + tc (r.startSeconds + r.durationSeconds) + " ("
             + duration (r.durationSeconds) + "), " + number (r.sampleRate / 1000.0, 1) + " kHz. " + escape (r.timecodeSource) + ". " + escape (r.channels) + ".</p>";

        // The score over time, one point a second: under 50 in red
        if (! r.timeline.empty())
        {
            const double width = 1000.0, height = 70.0, n = (double) r.timeline.size();
            std::string path, low;
            bool penDown = false;

            for (size_t i = 0; i < r.timeline.size(); ++i)
            {
                const double x = width * (double) i / std::max (1.0, n - 1.0);

                if (r.timeline[i] < 0.0f)
                {
                    penDown = false;
                    continue;
                }

                const double y = height - height * r.timeline[i] / 100.0;
                path += (penDown ? "L" : "M") + number (x, 1) + " " + number (y, 1);
                penDown = true;

                if (r.timeline[i] < 50.0f)
                    low += "<rect x=\"" + number (x, 1) + "\" y=\"0\" width=\"" + number (std::max (1.0, width / n), 1) + "\" height=\"" + number (height, 0)
                         + "\" fill=\"#c4271b\" opacity=\"0.12\"/>";
            }

            h += "<svg viewBox=\"0 0 " + number (width, 0) + " " + number (height, 0) + "\" width=\"100%\" height=\"70\" preserveAspectRatio=\"none\">"
                 "<rect width=\"100%\" height=\"100%\" fill=\"#f7f7f9\"/>" + low
                 + "<line x1=\"0\" x2=\"" + number (width, 0) + "\" y1=\"" + number (height / 2.0, 1) + "\" y2=\"" + number (height / 2.0, 1)
                 + "\" stroke=\"#bbb\" stroke-dasharray=\"4 4\"/><path d=\"" + path + "\" fill=\"none\" stroke=\"#3a6fd8\" stroke-width=\"1.5\"/></svg>";
            h += "<p class=\"note\">" + T ("Bass robustness over the reel, the lowest value of each second (dashed: 50; red: under 50; gaps: no bass).",
                                           "Robustesse du grave le long de la bobine, la plus basse de chaque seconde (tirets : 50 ; rouge : sous 50 ; trous : pas de grave).") + "</p>";
        }

        // The integrated result, in detail
        h += "<h3>" + T ("Integrated (the verdict)", "Intégré (le verdict)") + "</h3>"
             + integratedDetail (r.integrated, r.integratedBands, r.tuning.toleranceDb[(size_t) r.level]);
        h += "<h3>" + T ("Over time (short-term, 3 s)", "Dans le temps (court terme, 3 s)") + "</h3>";

        if (r.verdict.hasBass)
            h += "<p class=\"" + std::string (r.verdict.ceilingPass ? "pass" : "fail") + "\">"
                 + (r.verdict.ceilingPass ? T ("Short-term ceiling (5 dB) never exceeded.", "Plafond court terme (5 dB) jamais dépassé.")
                                          : T ("Short-term ceiling (5 dB) exceeded for ", "Plafond court terme (5 dB) dépassé pendant ")
                                                + duration (r.verdict.overCeilingSeconds) + T ("; most at ", " ; le plus à ") + tc (r.verdict.ceilingAt) + ": "
                                                + escape (explain (r.ceilingWhy)))
                 + "</p>";

        // The channels analysed and their bass: a screen left silent by the channel assignment shows here
        if (r.bassSeconds > 0.0)
        {
            const char* names[] = { "L", "C", "R", "LFE" };
            h += "<table><tr><th>" + T ("Bass 20-120 Hz, as recorded (RMS)", "Grave 20-120 Hz, tel qu'enregistré (RMS)") + "</th>";

            for (const char* n : names)
                h += "<th>" + std::string (n) + "</th>";

            h += "</tr><tr><td></td>";

            for (size_t c = 0; c < 4; ++c)
                h += "<td class=\"n\">" + (r.channelBassDbfs[c] > -200.0 ? number (r.channelBassDbfs[c], 1) + " dBFS" : std::string ("-")) + "</td>";

            h += "</tr></table>";
            const double screen = std::max ({ r.channelBassDbfs[0], r.channelBassDbfs[1], r.channelBassDbfs[2] });

            if (screen < r.channelBassDbfs[3] - 30.0 || screen < -90.0)
                h += "<p class=\"fail\">" + T ("Check the channel assignment: the channels taken as L, C and R carry almost no bass. If they are not the "
                                                "screen channels, the whole analysis of this reel is wrong.",
                                                "Vérifier l'attribution des voies : les voies prises pour L, C et R n'ont presque pas de grave. Si ce ne sont "
                                                "pas les voies d'écran, toute l'analyse de cette bobine est fausse.") + "</p>";
        }

        // Why the score is low: the three factors over the reel, then the systems that were the worst case
        if (r.bassSeconds > 0.0)
        {
            h += "<table><tr><th>" + T ("What lowers the score (mean over the bass time)", "Ce qui fait baisser le score (moyenne sur le temps de grave)")
                 + "</th><th>" + T ("Mean cost", "Coût moyen") + "</th></tr>";
            h += "<tr><td>" + T ("LFE and screen interfere on a conforming playback system", "LFE et écran interfèrent sur un système de lecture conforme")
                 + "</td><td class=\"n\">" + number (100.0 * r.meanInteraction, 0) + " %</td></tr>";
            h += "<tr><td>" + T ("Bass leans on the LFE (lost without it)", "Le grave repose sur le LFE (perdu sans lui)") + "</td><td class=\"n\">"
                 + number (100.0 * r.meanDependence, 0) + " %</td></tr>";
            h += "<tr><td>" + T ("A subwoofer 1 to 3 dB off its level moves the bass", "Un sub décalé de 1 à 3 dB déplace le grave") + "</td><td class=\"n\">"
                 + number (100.0 * r.meanLevelDependence, 0) + " %</td></tr></table>";

            if (! r.systems.empty())
            {
                h += "<table><tr><th>" + T ("Worst playback system", "Pire système de lecture") + "</th><th>" + T ("Time as the worst", "Temps en pire cas")
                     + "</th><th>" + T ("Largest change", "Plus grand écart") + "</th></tr>";

                for (size_t i = 0; i < r.systems.size() && i < 6; ++i)
                {
                    const auto& s = r.systems[i];
                    h += "<tr><td>" + escape (systemName (s.name)) + "</td><td class=\"n\">" + duration (s.seconds) + "</td><td class=\"n\">" + number (s.worstChangeDb, 1)
                         + " dB" + (s.band >= 0 ? T (" at ", " à ") + bandNames[s.band] : std::string()) + "</td></tr>";
                }

                h += "</table>";
            }
        }

        if (! r.worst.empty())
        {
            h += "<table><tr><th>" + T ("Out of tolerance from", "Hors tolérance de") + "</th><th>" + T ("to", "à") + "</th><th>"
                 + T ("Length", "Durée") + "</th><th>" + T ("Lowest", "Plus bas") + "</th><th>" + T ("Why (at the lowest)", "Pourquoi (au plus bas)")
                 + "</th></tr>";

            for (const auto& m : r.worst)
                h += "<tr><td>" + tc (m.at) + "</td><td>" + tc (m.end) + "</td><td class=\"n\">" + duration (m.end - m.at) + "</td><td class=\"n "
                     + scoreClass (m.robustness) + "\">" + number (m.robustness, 0) + "</td><td>" + escape (explain (m.why)) + "</td></tr>";

            h += "</table>";

            if (r.passagesTotal > r.worst.size())
                h += "<p class=\"note\">" + std::to_string (r.worst.size()) + T (" most costly passages of ", " passages les plus coûteux sur ")
                     + std::to_string (r.passagesTotal) + ".</p>";
        }

        if (! r.deliverables.empty())
        {
            h += "<table><tr><th>" + T ("Deliverable check", "Contrôle du livrable") + "</th><th>" + T ("Result", "Résultat") + "</th><th>"
                 + T ("Where", "Où") + "</th></tr>";

            for (const auto& d : r.deliverables)
                h += "<tr><td>" + escape (d.name) + "</td><td class=\"" + (d.pass ? "pass" : "fail") + "\">" + escape (d.result) + "</td><td>"
                     + (d.at >= 0.0 ? tc (d.at) : std::string ("-")) + "</td></tr>";

            h += "</table>";
        }

        h += "<table><tr><th>" + T ("Start", "Début") + "</th><th>" + T ("End", "Fin") + "</th><th>" + T ("What", "Quoi") + "</th><th>"
             + T ("Ch.", "Voie") + "</th><th>" + T ("Detail", "Détail") + "</th></tr>";

        if (r.events.empty())
            h += "<tr><td colspan=\"5\">" + T ("Nothing logged.", "Rien de noté.") + "</td></tr>";

        for (const auto& e : r.events)
            h += "<tr><td>" + tc (e.start) + "</td><td>" + tc (e.end) + "</td><td>" + EventLog::kindName (e.kind, french) + "</td><td>"
                 + LogEvent::channelName (e.channel) + "</td><td>" + escape (e.detail) + "</td></tr>";

        h += "</table>";
    }

    h += "<p class=\"note\">SubGUARD. " + T ("Events are stamped when they are seen: the Phase Alert averages over its Integration time.",
                                              "Les événements sont datés quand ils sont vus : la Phase Alert moyenne sur son temps d'intégration.") + "</p></body></html>";
    return h;
}

} // namespace subguard
