#include "OfflineAnalysis.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace subguard
{

namespace
{
    // The bands the downmix without LFE makes inaudible: the share of the bass heard is the band's
    // power (from its level) times the share of listeners who hear it, as the simulator weights it
    std::vector<ReelReport::Why::Lost> lostBands (const Translation& t)
    {
        std::vector<ReelReport::Why::Lost> lost;

        for (const auto& c : t.chains)
            if (c.kind == ChainResult::Kind::stereo)
            {
                double heard[ChainResult::numBands] = {}, total = 0.0;

                for (int b = 0; b < ChainResult::numBands; ++b)
                {
                    heard[b] = std::pow (10.0, t.bandSplDb[(size_t) b] / 10.0) * t.bandAudible[(size_t) b];
                    total += heard[b];
                }

                for (int b = 0; b < ChainResult::numBands; ++b)
                    if (c.bandRated[(size_t) b] > 0.0)
                        lost.push_back ({ b, heard[b] / (total + 1e-300), c.bandRated[(size_t) b] });
            }

        return lost;
    }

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

    // The score is worked out by the runner, as for the live display (AnalysisRunner::Scoring)

    AlertTracker alerts;
    EventLog log;
    log.rules = settings.rules;
    Snapshot snap;

    // Until the averages hold enough of the signal: the correlation's time constant, and twice the score's
    const double warmup = settings.warmupSeconds >= 0.0 ? settings.warmupSeconds
                                                        : std::max (settings.engine.tauCorrelation, 2.0 * settings.engine.tauSimulation);
    AnalysisRunner::Scoring scoring;
    scoring.tuning = settings.tuning;
    scoring.level = settings.level;
    scoring.lfeGainDb = settings.lfeGainDb;
    scoring.warmupSeconds = warmup;
    runner.setScoring (scoring);

    // Read at the runner's pace: one score every scoreHops analysis steps
    const long long evalFrames = (long long) runner.hopFrames() * AnalysisRunner::scoreHops;
    const double evalSeconds = (double) evalFrames / sampleRate;
    long long lastScore = 0;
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
        w.levelScoredDb = t.levelScoredDb;

        w.lost = lostBands (t);

        if (t.worstChain >= 0 && (size_t) t.worstChain < t.chains.size() && t.interaction > 0.0)
        {
            const auto& c = t.chains[(size_t) t.worstChain];
            w.system = c.name;

            if (t.moore)
            {
                w.band = -1;                    // the ear hears the whole bass: its change in dB of the tolerance scale
                w.changeDb = c.heardChangeDb;
            }
            else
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
    double noLfeSeconds = 0.0;      // bass, but nothing in the LFE: no score


    const auto evaluate = [&]
    {
        if (! runner.take (snap) || snap.scoreCount == lastScore)
            return;

        lastScore = snap.scoreCount;
        alerts.update (snap.analysis, settings.alert, evalSeconds);
        const auto& t = snap.translation;

        const double now = startSeconds + (double) done / sampleRate;

        if (! snap.scored)
            return;

        log.observe (now, evalSeconds, EventLog::observation (alerts, t, snap.events));
        verdict.add (t.robustness, t.robustnessUpper, t.robustnessLower, t.hasBass, t.bassHeard, t.bassSplDb);
        noLfeSeconds += t.noLfe ? evalSeconds : 0.0;
        r.integratedBass.add (snap.analysis, t, evalSeconds);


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
    // The verdict: every short-term value heard within the tolerance; the integrated result for information
    r.verdict = r.shortTermStats;
    r.verdict.noLfe = ! r.verdict.hasBass && noLfeSeconds > 0.0;
    r.verdict.integratedScore = judge (r.integratedBass, settings.tuning, settings.level, settings.lfeGainDb, r.integrated, &r.integratedBands).score;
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
    v.gatedSeconds = seconds;
    (void) gateDb;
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
    auto v = Verdict::evaluate (shortTerm, block);
    v.noLfe = ! v.hasBass && std::any_of (reels.begin(), reels.end(), [] (const ReelReport& r) { return r.verdict.noLfe; });

    if (! reels.empty())
        v.integratedScore = judge (all, reels.front().tuning, reels.front().level, reels.front().lfeGainDb, t, bands).score;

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
         "body{font-family:-apple-system,BlinkMacSystemFont,'Helvetica Neue',Arial,sans-serif;color:#1d1d1f;background:#f2f2f5;margin:0;padding:28px}"
         "main{max-width:1180px;margin:0 auto}"
         "h1{font-size:26px;font-weight:700;letter-spacing:-0.01em;margin:0 0 4px}"
         "h2{font-size:19px;margin:0 0 10px;padding-bottom:8px;border-bottom:1px solid #e5e5ea}"
         "h3{font-size:14px;text-transform:uppercase;letter-spacing:0.04em;color:#6e6e73;margin:22px 0 6px}"
         ".card{overflow-x:auto;background:#fff;border-radius:14px;box-shadow:0 1px 3px rgba(0,0,0,.08),0 8px 24px rgba(0,0,0,.04);padding:22px 26px;margin:18px 0}"
         "p.note{color:#6e6e73;font-size:12.5px;line-height:1.45;margin:4px 0 12px}"
         "table{border-collapse:separate;border-spacing:0;font-size:13px;margin:8px 0 14px;width:100%}"
         "th,td{border-bottom:1px solid #ececf0;padding:6px 10px;text-align:left;vertical-align:top}"
         "th{background:#f7f7fa;font-weight:600;color:#3a3a3c;font-size:12px}"
         "tr:last-child td{border-bottom:none}"
         "td.n{text-align:right;font-variant-numeric:tabular-nums;white-space:nowrap}"
         ".good{color:#1f7a3a;font-weight:600}.fair{color:#a86a00;font-weight:600}.bad{color:#c4271b;font-weight:600}"
         ".pass{color:#1f7a3a;font-weight:600}.fail{color:#c4271b;font-weight:600}.doubt{color:#a86a00;font-weight:600}"
         "td.pass,td.fail,td.doubt{white-space:nowrap}"
         "svg{display:block;margin:6px 0 8px;border-radius:8px}"
         "@media print{body{background:#fff;padding:0}.card{box-shadow:none;border:1px solid #ddd;page-break-inside:avoid}}"
         "</style></head><body><main>";
    h += "<h1>" + escape (title) + "</h1>";
    h += "<p class=\"note\">" + T ("Bass robustness, as the ear hears it (loudness model of Moore et al., ISO 532-3): 100 = no change on any playback system; 75 = 1 dB at Medium (under it, orange: within the norms, not perfect); 50 = the tolerance of SMPTE ST 202, or something heard only in the LFE, lost without it (under it, red: refused); 0 = a doubling of loudness past the tolerance. "
                                   "Decision (ISO 14253-1, JCGM 106): each value is also read with every band moved by its expanded measurement uncertainty (k = 2: 2.7 dB at 20-30 Hz, 1.5 dB above). FAIL: a value under 50 even with the uncertainty in its favour (non-conformity proven); INCONCLUSIVE: values under 50 as measured, none proven; PASS: every value at 50 or more. "
                                   "Timecode ", "Robustesse du grave, telle que l'oreille l'entend (modèle de sonie de Moore et al., ISO 532-3) : 100 = aucun écart sur aucun système de lecture ; 75 = 1 dB en Medium (dessous, orange : dans les normes, pas parfait) ; 50 = la tolérance de la SMPTE ST 202, ou une chose entendue seulement dans le LFE, perdue sans lui (dessous, rouge : refusé) ; 0 = un doublement de sonie au-delà de la tolérance. "
                                   "Décision (ISO 14253-1, JCGM 106) : chaque valeur est aussi lue avec chaque bande décalée de son incertitude de mesure élargie (k = 2 : 2,7 dB de 20 à 30 Hz, 1,5 dB au-dessus). ÉCHOUÉ : une valeur sous 50 même avec l'incertitude en sa faveur (non-conformité prouvée) ; NON CONCLUANT : des valeurs sous 50 mesurées, aucune prouvée ; RÉUSSI : chaque valeur à 50 ou plus. "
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

    // A cost as a percentage: one decimal under 1 %, so that a cost is never shown as "0 %"
    const auto percentCost = [] (double x) { return number (100.0 * x, 100.0 * x < 1.0 ? 1 : 0) + " %"; };
    const auto explain = [&T, &bandNames, &systemName] (const ReelReport::Why& w)
    {
        // Each of the three judges as a score (100 = nothing wrong, 50 = the limit), the lowest first:
        // it is the one that sets the score
        struct Part { double score; std::string text; };
        std::vector<Part> parts;
        const auto scoreOf = [] (double cost) { return 100.0 * (1.0 - std::clamp (cost, 0.0, 1.0)); };

        if (w.interaction > 0.0)
            parts.push_back ({ scoreOf (w.interaction),
                               T ("playback systems: worst on ", "systèmes de lecture : pire sur ") + systemName (w.system)
                               + (w.band >= 0 ? ", " + number (w.changeDb, 1) + T (" dB at ", " dB à ") + bandNames[w.band]
                                              : T (", the bass heard ", ", grave entendu ") + (w.changeDb >= 0.0 ? "+" : "") + number (w.changeDb, 1) + " dB") });

        if (w.dependence > 0.0)
        {
            std::string bands;
            for (const auto& l : w.lost)
                bands += (bands.empty() ? "" : ", ") + std::string (bandNames[l.band]);

            parts.push_back ({ scoreOf (w.dependence),
                               T ("downmix without the LFE: a sound heard only in the LFE is lost", "repli sans LFE : un son entendu seulement dans le LFE se perd")
                               + (bands.empty() ? std::string() : " (" + bands + ")") });
        }

        if (w.levelDependence > 0.0)
            parts.push_back ({ scoreOf (w.levelDependence),
                               T ("subwoofer 1 to 3 dB off its level: the bass moves ", "sub décalé de 1 à 3 dB : le grave bouge de ")
                               + (w.levelScoredDb >= 0.0 ? "+" : "") + number (w.levelScoredDb, 1)
                               + T (" dB more than expected (worst case)", " dB de plus que prévu (pire cas)") });

        std::sort (parts.begin(), parts.end(), [] (const Part& a, const Part& b) { return a.score < b.score; });
        std::string text;

        for (const auto& p : parts)
            if (p.score < 99.5)
                text += (text.empty() ? "" : "; ") + p.text + T (": score ", " : score ") + number (p.score, 0);

        return text.empty() ? T ("within the tolerance on every system", "dans la tolérance sur tous les systèmes") : text;
    };

    // The factor that costs the most over a reel, and the system behind the interaction
    const auto mainCause = [&T, &systemName] (const ReelReport& r)
    {
        const double i = r.meanInteraction, d = r.meanDependence, l = r.meanLevelDependence;

        if (std::max ({ i, d, l }) <= 0.0)
            return T ("none", "aucune");

        if (i >= d && i >= l)
            return T ("interference", "interférence") + (r.systems.empty() ? std::string() : " (" + escape (systemName (r.systems.front().name)) + ")");

        return d >= l ? T ("bass leans on the LFE", "grave dans le LFE") : T ("subwoofer level", "niveau du sub");
    };

    // The verdict, built as the loudness standards build theirs
    const auto verdictCell = [&T] (const Verdict::Result& v)
    {
        if (! v.hasBass)
            return "<td class=\"pass\">" + T ("PASS", "RÉUSSI") + " (100, " + (v.noLfe ? T ("no LFE", "pas de LFE") : T ("no bass", "pas de grave")) + ")</td>";

        if (v.pass)
            return "<td class=\"pass\">" + T ("PASS", "RÉUSSI") + "</td>";

        const std::string doubt = v.doubtSeconds > 0.0 ? duration (v.doubtSeconds) + T (" under 50 within the uncertainty", " sous 50 dans l'incertitude") : std::string();

        if (v.inconclusive)
            return "<td class=\"doubt\">" + T ("INCONCLUSIVE", "NON CONCLUANT") + " (" + doubt + ")</td>";

        return "<td class=\"fail\">" + T ("FAIL", "ÉCHOUÉ") + " (" + duration (v.refusedSeconds) + T (" out of tolerance, proven", " hors tolérance, prouvé")
               + (doubt.empty() ? std::string() : ", " + doubt) + ")</td>";
    };

    // The integrated result in detail: the factors, then band by band what the screen and the LFE
    // carry and what each playback system does, against the tolerance
    const auto integratedDetail = [&] (const Translation& t, const std::array<ReelReport::Band, ChainResult::numBands>& bands, double tolerance)
    {
        std::string d;

        if (! t.hasBass)
            return d;

        const auto& cost = percentCost;
        const auto out = [tolerance] (double db) { return std::abs (db) > tolerance + 1e-9; };
        const auto cell = [&] (double db)
        {
            return std::string ("<td class=\"n") + (out (db) ? " bad" : "") + "\">" + number (db, 1, true) + "</td>";
        };

        // The downmix without LFE is judged on detectability: red only where a band heard becomes inaudible
        const auto downmixCell = [&] (const ChainResult& c, int b)
        {
            const bool lost = c.bandRated[(size_t) b] > 0.0;
            return std::string ("<td class=\"n") + (lost ? " bad" : "") + "\">" + number (c.bandChangeDb[(size_t) b], 1, true)
                   + (lost ? T (" (inaudible)", " (inaudible)") : std::string()) + "</td>";
        };

        d += "<table><tr><th>" + T ("Integrated score", "Score intégré") + "</th><th class=\"n\">" + number (t.robustness, 0)
             + "</th><th>" + T ("= 100 x (1 - interference) x (1 - LFE dependence) x (1 - level dependence)",
                                "= 100 x (1 - interférence) x (1 - dépendance au LFE) x (1 - dépendance au niveau)") + "</th></tr>";
        d += "<tr><td>" + T ("Interference on the worst system", "Interférence sur le pire système") + "</td><td class=\"n\">" + cost (t.interaction) + "</td><td>"
             + (t.worstChain >= 0 && t.interaction > 0.0 ? escape (systemName (t.chains[(size_t) t.worstChain].name)) : std::string ("-")) + "</td></tr>";
        {
            ReelReport::Why w;
            w.dependence = t.dependence;
            w.lfeShare = t.lfeShare;
            w.lost = lostBands (t);
            d += "<tr><td>" + T ("Dependence on the LFE (detectability without it)", "Dépendance au LFE (détectabilité sans lui)") + "</td><td class=\"n\">"
                 + cost (t.dependence) + "</td><td>" + (t.dependence > 0.0 ? escape (explain (w))
                                                                           : T ("every band heard stays heard without the LFE", "chaque bande entendue le reste sans le LFE"))
                 + "</td></tr>";
        }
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
                 + (stereo != nullptr ? downmixCell (*stereo, b) : std::string ("<td>-</td>"))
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
                d += c.kind == ChainResult::Kind::stereo ? downmixCell (c, b) : cell (c.bandChangeDb[(size_t) b]);

            d += "<td class=\"n\">" + cost (c.penalty) + "</td></tr>";
        }

        d += "</table><p class=\"note\">" + T ("Changes against the mix as approved, in dB; in red, beyond the tolerance of ",
                                               "Écarts face au mix validé, en dB ; en rouge, au-delà de la tolérance de ")
             + number (tolerance, 1) + " dB; " + T ("for the downmix without LFE, where a band heard becomes inaudible (Free TV OP-60, detectability). ",
                                                                       "pour le repli sans LFE, là où une bande entendue devient inaudible (Free TV OP-60, détectabilité). ")
             + T ("A band costs nothing within the tolerance, then in proportion to what goes beyond it, "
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
        h += "<section class=\"card\">";
        h += "<table><tr><th>" + T ("Programme verdict", "Verdict du programme") + "</th>" + verdictCell (programme) + "<td>"
             + T ("tolerance ", "tolérance ") + reels.front().verdictLevel + " (" + number (tolerance, 0) + " dB), "
             + (reels.front().lfeGainDb > 0.0 ? T ("LFE +10 dB, ", "LFE +10 dB, ") : T ("LFE as recorded, ", "LFE tel qu'enregistré, "))
             + T ("listening at ", "écoute à ") + number (reels.front().tuning.listeningLevelDbC, 0) + " dB(C), "
             + duration (programme.gatedSeconds) + T (" of bass heard, lowest short-term score ", " de grave entendu, score court terme le plus bas ")
             + number (programme.score, 0) + T ("; integrated score (information) ", " ; score intégré (information) ") + number (programme.integratedScore, 0)
             + "</td></tr></table>";
        h += "<p class=\"note\">" + T ("Verdict: every short-term value (3 s, EBU Tech 3341) whose bass the median listener hears (ISO 226) must stay within "
                                        "the tolerance (SMPTE ST 202) on every playback system of a conforming 3.1 cinema. No percentile, no averaging, no "
                                        "ceiling: no standard says how long a bass may leave its tolerance. The integrated score (the whole reel averaged, "
                                        "then the systems) is given for information.",
                                        "Verdict : chaque valeur court terme (3 s, EBU Tech 3341) dont l'auditeur médian entend le grave (ISO 226) doit rester "
                                        "dans la tolérance (SMPTE ST 202) sur chaque système de lecture d'un cinéma 3.1 conforme. Ni percentile, ni moyenne, "
                                        "ni plafond : aucune norme ne dit combien de temps un grave peut sortir de sa tolérance. Le score intégré (toute la "
                                        "bobine moyennée, puis les systèmes) est donné pour information.")
             + "</p></section>";

        if (reels.size() > 1)
            h += "<section class=\"card\"><h2>" + T ("Programme, integrated (information)", "Programme, intégré (information)") + "</h2>"
                 + integratedDetail (programmeIntegrated, programmeBands, tolerance) + "</section>";
    }

    // Summary, one row a reel
    h += "<section class=\"card\"><table><tr><th>" + T ("Reel", "Bobine") + "</th><th>" + T ("Verdict", "Verdict") + "</th><th>" + T ("Start", "Début") + "</th><th>" + T ("Length", "Durée") + "</th><th>"
         + T ("Bass", "Grave") + "</th><th>" + T ("Short-term mean", "Moyenne court terme") + "</th><th>" + T ("Short-term 10 %", "10 % court terme")
         + "</th><th>" + T ("Min", "Min") + "</th><th>" + T ("Under 50", "Sous 50") + "</th><th>" + T ("Main cause", "Cause principale") + "</th><th>"
         + T ("Bass in the LFE", "Grave dans le LFE")
         + "</th><th>" + T ("Phase Alert L / C / R", "Phase Alert L / C / R") + "</th><th>" + T ("LFE timing", "Calage LFE") + "</th><th>"
         + T ("Screen antiphase", "Antiphase écran") + "</th><th>" + T ("Checks", "Contrôles") + "</th></tr>";

    for (const auto& r : reels)
    {
        const int failed = (int) std::count_if (r.deliverables.begin(), r.deliverables.end(), [] (const DeliverableFinding& d) { return ! d.pass && d.fatal; });
        const int remarks = (int) std::count_if (r.deliverables.begin(), r.deliverables.end(), [] (const DeliverableFinding& d) { return ! d.pass && ! d.fatal; });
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
             + "</td><td class=\"" + (failed > 0 ? "fail" : remarks > 0 ? "fair" : "pass") + "\">" + (r.deliverables.empty() ? "-" : failed > 0 ? std::to_string (failed) + T (" failed", " en défaut") : "OK")
             + (remarks > 0 ? ", " + std::to_string (remarks) + T (" remark(s)", " remarque(s)") : std::string())
             + "</td></tr>";
    }

    h += "</table></section>";

    // Each reel
    for (const auto& r : reels)
    {
        h += "<section class=\"card\"><h2>" + escape (r.name) + "</h2><p class=\"note\">" + tc (r.startSeconds) + " - " + tc (r.startSeconds + r.durationSeconds) + " ("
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
        h += "<h3>" + T ("Integrated (for information: the whole reel averaged)", "Intégré (pour information : toute la bobine moyennée)") + "</h3>"
             + integratedDetail (r.integrated, r.integratedBands, r.tuning.toleranceDb[(size_t) r.level]);
        h += "<h3>" + T ("Over time (short-term, 3 s): the verdict", "Dans le temps (court terme, 3 s) : le verdict") + "</h3>";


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
            h += "<table><tr><th>" + T ("Deliverable check (only the true peak has a sourced limit)", "Contrôle du livrable (seule la crête vraie a une limite sourcée)") + "</th><th>" + T ("Result", "Résultat") + "</th><th>"
                 + T ("Where", "Où") + "</th></tr>";

            for (const auto& d : r.deliverables)
                h += "<tr><td>" + escape (d.name) + (d.fatal ? std::string() : T (" (information)", " (information)")) + "</td><td class=\""
                     + (! d.fatal ? "" : d.pass ? "pass" : "fail") + "\">" + escape (d.result) + "</td><td>"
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

        h += "</table></section>";
    }

    h += "<p class=\"note\">SubGUARD. " + T ("Events are stamped when they are seen: the Phase Alert averages over its Integration time.",
                                              "Les événements sont datés quand ils sont vus : la Phase Alert moyenne sur son temps d'intégration.") + "</p></main></body></html>";
    return h;
}

} // namespace subguard
