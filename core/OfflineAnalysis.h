// Offline file analysis: a reel (or any file) run through exactly what the live
// input goes through (the engine, the Phase Alert, the playback simulation, the
// event log), faster than real time, then summed up in a report per reel.
// Portable C++17: the app reads the files and hands over the audio.

#pragma once

#include "AlertTracker.h"
#include "AnalysisRunner.h"
#include "EventLog.h"
#include "PlaybackSim.h"
#include "Integrated.h"
#include "Verdict.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace subguard
{

struct ReelSettings
{
    Settings engine;
    TransientSettings transients;
    AlertTracker::Options alert;
    PlaybackSimulator::Tuning tuning;
    PlaybackSimulator::Level level = PlaybackSimulator::Level::medium;     // the reference level (SMPTE ST 202, octave bands)
    double lfeGainDb = 10.0;
    double windowSeconds = 1.0;             // the engine's time / frequency window
    double evaluateSeconds = 0.1;           // the score and the log are worked out this often
    double warmupSeconds = -1.0;            // the start, while the averages fill: not logged, not counted (-1: the correlation averaging time)
    EventLog::Rules rules;
};

/** A check of the delivered file, beyond the mix itself (filled by DeliverableChecks). */
struct DeliverableFinding
{
    std::string name, result;
    bool pass = true;
    double at = -1.0;           // timeline seconds of the worst place, -1 when it does not apply
    bool fatal = true;          // false: a remark (threshold a hypothesis, common practice differs), not a failed delivery
};

struct ReelReport
{
    std::string name;
    double sampleRate = 0.0;
    double startSeconds = 0.0;              // timecode of the first sample, in seconds
    double durationSeconds = 0.0;
    std::string timecodeSource;             // where the start came from (BWF time reference, reel number)
    std::string channels;                   // how the channels were found

    // The bass, over the time it plays
    double bassSeconds = 0.0;
    double robustnessMean = 100.0, robustnessMin = 100.0, robustnessP10 = 100.0;
    double secondsUnder50 = 0.0, secondsUnder75 = 0.0;
    double lfeShareMean = 0.0;              // share of the bass in the LFE, mean over the bass time
    double secondsLfeOverScreen = 0.0;      // LFE more than 6 dB above the screen
    double antiphaseWorstDb = 0.0, antiphaseWorstAt = -1.0;
    std::array<double, 3> alertSeconds {};  // Phase Alert on L, C, R
    int lfeTimingEvents = 0;

    // Why the score is what it is at one moment: its three factors, the system
    // behind the interaction and its worst band, the LFE's share of the bass
    struct Why
    {
        double robustness = 100.0, interaction = 0.0, dependence = 0.0, levelDependence = 0.0;
        double lfeShare = 0.0, downmixChangeDb = 0.0, levelMeanDb = 0.0, levelScoredDb = 0.0;
        std::string system;         // the worst playback system (empty: none moves the bass)
        int band = -1;              // its band that moves most (0: 20-30, 1: 30-60, 2: 60-90, 3: 90-120 Hz)
        double changeDb = 0.0;      // and by how much

        // The downmix without LFE (detectability): each band that becomes inaudible, its share of
        // the bass heard, and the share of listeners who lose it
        struct Lost { int band = -1; double share = 0.0, listeners = 0.0; };    // listeners: the band's cost (1 - share of listeners still hearing it)
        std::vector<Lost> lost;
    };

    // A passage where the bass leaves the tolerance: from `at` to `end`, its lowest score and why
    struct Moment { double at = 0.0, robustness = 100.0; Why why; double end = 0.0; };
    size_t passagesTotal = 0;

    // Each analysed channel's bass (L, C, R, LFE as recorded), RMS 20-120 Hz over the bass time, dBFS
    std::array<double, 4> channelBassDbfs { { -300.0, -300.0, -300.0, -300.0 } };

    // Over the bass time: the mean of each factor, and the systems that were the worst case
    double meanInteraction = 0.0, meanDependence = 0.0, meanLevelDependence = 0.0;
    struct SystemShare { std::string name; double seconds = 0.0, worstChangeDb = 0.0; int band = -1; };
    std::vector<SystemShare> systems;       // most seconds first
    std::vector<Moment> worst;              // the passages out of tolerance, the most costly (at most ten), in time order
    std::vector<float> timeline;            // robustness, one value a second (-1: no bass)
    std::vector<Why> timelineWhy;           // the reasons at that lowest value

    // The verdict (see Verdict): every short-term value heard within the tolerance. `integrated`,
    // for information: the playback systems worked out on the whole reel averaged (IntegratedBass),
    // with every factor, system and band.
    Verdict::Result verdict;
    Translation integrated;
    struct Band { double screenDb = -300.0, lfeDb = -300.0; };     // integrated level of the screen sum and of the LFE as heard, dB SPL
    std::array<Band, ChainResult::numBands> integratedBands;
    IntegratedBass integratedBass;              // kept for the programme, every reel together
    PlaybackSimulator::Tuning tuning;
    PlaybackSimulator::Level level = PlaybackSimulator::Level::medium;
    double lfeGainDb = 10.0;

    // The short-term (3 s) values that count: the lowest, the time out of tolerance
    Verdict::Result shortTermStats;
    std::vector<Verdict::ShortTerm> shortTerm;
    double verdictBlockSeconds = 0.1;
    std::string verdictLevel;                   // the tolerance it was judged at (Soft, Medium, Strong)

    std::vector<LogEvent> events;
    std::vector<DeliverableFinding> deliverables;
    bool cancelled = false;
};

class OfflineAnalyzer
{
public:
    /** Pulls interleaved L, C, R, LFE frames; returns how many it gave, 0 at the end. */
    using Pull = std::function<int (float* interleaved, int maxFrames)>;

    /** Runs a reel. `progress` gets 0..1 and returns false to stop. */
    static ReelReport analyse (const std::string& name, double sampleRate, double startSeconds, long long totalFrames,
                               const Pull& pull, const ReelSettings& settings, const std::function<bool (double)>& progress = {});

    /** One page for all the reels: a summary table, then each reel with its findings and its events. */
    /** The programme's verdict: every reel's short-term values together. `integrated`, if given, receives
        the programme's integrated result (for information). */
    static Verdict::Result programmeVerdict (const std::vector<ReelReport>& reels, Translation* integrated = nullptr,
                                             std::array<ReelReport::Band, ChainResult::numBands>* bands = nullptr);

    /** The verdict of integrated blocks (a reel's, or several merged). */
    static Verdict::Result judge (const IntegratedBass&, const PlaybackSimulator::Tuning&, PlaybackSimulator::Level, double lfeGainDb,
                                  Translation& integrated, std::array<ReelReport::Band, ChainResult::numBands>* bands = nullptr);

    static std::string htmlReport (const std::vector<ReelReport>& reels, FrameRate rate, const std::string& title, bool french = false);
};

} // namespace subguard
