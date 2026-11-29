// Playback-system simulation and robustness score. Portable C++17.
//
// Question answered: once it leaves the dubbing stage, how far does the bass of
// this mix move from what was approved, across the ways it will be played?
//
// REFERENCE
//   The mix as heard on a calibrated stage: screen channels plus the LFE
//   10 dB above a screen channel (SMPTE RP 200), subwoofer on time and in
//   polarity.
//
// SYSTEMS
//   Each system is a pair of filters applied to F (L+C+R) and to the LFE before
//   they are summed. The power of the sum follows from the smoothed auto and
//   cross spectra the engine keeps, so nothing is re-filtered:
//
//     P = |Gf|^2 Sff + |Gl|^2 Sll + 2 Re (Gf . conj(Gl) . Sfl)
//
//   Cinema         subwoofer arriving -5 .. +5 ms from the screen, in either
//                  polarity (10 cases), and on time with the optional 25 Hz
//                  high-pass of SMPTE RP 2096-1 (2 cases).
//   Bass managed   home system: screen channels crossed over to the subwoofer
//                  (4th-order Linkwitz-Riley at 60, 80 or 100 Hz), LFE low-passed
//                  at 120 Hz; with and without a steep 120 Hz low-pass standing
//                  in for an encoder's LFE filter (a model, not Dolby's filter).
//   Stereo         the mix with its LFE left out, as in the Dolby and ITU-R
//                  BS.775 two-channel downmixes. Only the LFE is removed: the
//                  screen channels stay summed as in the reference.
//
//   Checked against a time-domain reference (tests: the same mix through real
//   filters and delays, band powers from one FFT): within 0.13 dB per band.
//
// FROM dB TO PERCEPTION
//   The difference between a system and the reference is taken per band, in dB.
//   ISO 226:2023 (phon to dB) and ISO 532-1:2017 (sone to phon) give how many
//   dB double the loudness of a low tone: around 80 phon 5.0 dB at 25 Hz, 5.6 dB
//   at 40 Hz, 6.4 dB at 70 Hz, 7.0 dB at 100 Hz (10 dB at 1 kHz); fewer near the
//   threshold, where loudness grows faster. Each band is then rated
//   (rateChange)
//
//     penalty = clamp ((|difference| - T) / doubling, 0, 1)
//
//   0 within the tolerance T (a conforming room may make that change), 1 when
//   the band is heard twice as loud or half as loud as the tolerance allows.
//   T follows the chosen level, from SMPTE ST 202: 3 dB (Soft), 2 dB (Medium),
//   1 dB (Strong). Bands are combined by their share of the bass heard.
//
// SCORE
//   Three risks, multiplied:
//
//     interaction = the highest (relevance x penalty) among the cinema and
//                   bass-managed systems, every relevance 1. The worst case,
//                   not an average: a mix that cancels on one conforming
//                   system is not made safe by the systems where it survives.
//     dependence  = the penalty of the stereo downmix without LFE, i.e. of
//                   what the bass loses wherever the LFE is missing, each
//                   frequency weighted by what the RP 2096-1 LFE high-pass
//                   (25 Hz, 12 dB/octave) lets through.
//     level dependence = the worst of the same systems with the subwoofer
//                   1, 2 and 3 dB too loud or too quiet (the tolerance of a
//                   calibrated subwoofer channel), rated as a system on its
//                   difference from what an unrelated LFE would give.
//
//     robustness = 100 . (1 - interaction) . (1 - dependence) . (1 - level dependence)
//     (the weights are the Tuning defaults below, adjustable in the Dev panel)
//
//   Anchors: screen alone 100; LFE identical to the screen 0 (an inverted
//   subwoofer cancels it); LFE alone about 5; 50 when on the worst system the
//   bass leaves the tolerance by half a doubling of loudness.
//
//   The spectra behind it are averaged with a 1.5 s time constant: the
//   variance of a 3 s window, the short-term of EBU Tech 3341.
//
// Cross terms that chance alone could produce are removed first, so unrelated
// signals are never reported as interacting.

#pragma once

#include "LfeEngine.h"
#include "MooreLoudness.h"

#include <array>
#include <string>
#include <vector>

namespace subguard
{

struct ChainResult
{
    enum class Kind { cinema, bassManaged, stereo, other };

    Kind kind = Kind::cinema;
    std::string name;
    double delayMs = 0.0;       // cinema: subwoofer offset
    bool inverted = false;      // cinema: subwoofer polarity
    double crossoverHz = 0.0;   // bass managed
    bool encoderFilter = false; // bass managed: LFE through the encoder low-pass model
    bool subHighPass = false;   // cinema: subwoofer with the optional 25 Hz high-pass, 12 dB/octave (SMPTE RP 2096-1)
    int other = -1;             // other systems: which (PlaybackSimulator::OtherSystem)

    static constexpr int numBands = 4;
    double changeDb = 0.0;                          // bass against the reference, 20-120 Hz (all bands together)
    double minChangeDb = 0.0, maxChangeDb = 0.0;    // the band that changes most down and most up
    std::array<double, numBands> bandRated {};      // other systems: each band's own rating, 0 .. 1 (before its weight)
    std::array<double, numBands> bandChangeDb {};   // same per band (20-30, 30-60, 60-90, 90-120 Hz)
    double penalty = 0.0;                           // 0..1, perceptual, see the header comment
    double penaltyUpper = 0.0, penaltyLower = 0.0;  // the same with every band moved by the expanded uncertainty toward
                                                    // conformity (penaltyUpper, for robustnessUpper) and away from it (penaltyLower)
    double weight = 0.0;                            // relevance, 0..1: how much this system counts
    double loudnessRatio = 1.0;                     // Zwicker model: loudness of the bass here against the reference
    double heardChangeDb = 0.0;                     // the ear (Moore): the change heard, in dB of the tolerance scale
                                                    // (the tolerance T for a change of loudness worth T dB), signed
};

struct Translation
{
    static constexpr double bandEdges[4] = { 30.0, 60.0, 90.0, 120.0 };     // overlap bands

    bool hasBass = false;               // false: silence, or no LFE heard (noLfe): nothing to score
    // The LFE alone, as heard: the share of listeners who hear it in its most audible band
    // (ISO 226:2023 threshold, median listener ISO 28961, point by point as the reference).
    // noLfe: the LFE is not heard alone and cannot move a heard band by more than the
    // measurement's uncertainty (PlaybackSim.cpp): no LFE / screen relation to judge, no score.
    double lfeHeard = 0.0;
    bool noLfe = false;
    bool zwicker = false;               // rated with the Zwicker loudness model (ISO 532-1) rather than band by band
    bool moore = false;                 // rated with the Moore model (ISO 532-3): referenceSone is then its long-term loudness
    double referenceSone = 0.0;         // Zwicker model: loudness of the reference bass (sone, diffuse field)

    std::vector<ChainResult> chains;
    double robustness = 100.0;          // 0..100
    // The same with each band's reading moved by the expanded measurement uncertainty
    // (PlaybackSimulator::expandedUncertaintyDb), toward conformity (upper) and away from it
    // (lower): the decision rule of ISO 14253-1 / JCGM 106 (see Verdict)
    double robustnessUpper = 100.0, robustnessLower = 100.0;
    double interaction = 0.0;           // 0..1, worst relevance x penalty among cinema and bass-managed systems
    double dependence = 0.0;            // 0..1, how much the bass rests on the LFE
    int worstChain = -1;                // the system behind `interaction`

    // Level dependence: what happens to the bass when the subwoofer is not at
    // its calibrated level. Against an LFE unrelated to the screen, whose
    // bass simply follows the power sum, how much more (a boost out of a
    // cancellation) or less (a cancellation setting in) the bass moves.
    // Loudness of the reference bass in each rating band, at the chosen
    // listening level (ISO 226:2023): its level in phon, and how many dB
    // double it there. This is what turns a level change into a sensation.
    std::array<double, ChainResult::numBands> bandSplDb {}, bandPhon {}, bandDoublingDb {};

    // Share of listeners who hear the reference bass of each band, 0..1 (see
    // PlaybackSimulator::audibleShare): 1 when audibility is switched off.
    std::array<double, ChainResult::numBands> bandAudible { { 1.0, 1.0, 1.0, 1.0 } };

    // The bass as a whole, for the verdict's gates (see Verdict): the share of
    // listeners who hear it (its most audible band) and its level, dB SPL at
    // the listening level, the four bands summed in power.
    double bassHeard = 0.0, bassSplDb = -300.0;

    // Audibility, point by point: the reference's bass at each grid point of a
    // band (its weight in the band, its frequency, and its level summed over
    // one auditory filter around it, dB SPL). A band's audibility is the share
    // of its power above threshold, each point against the threshold at its
    // own frequency: between 31.5 and 63 Hz the threshold falls by about 22 dB,
    // too much for one value per band.
    struct AudibilityPoint { double weight, hz, levelDb; };
    std::array<std::vector<AudibilityPoint>, ChainResult::numBands> audibilityProfile;

    /** Share of a band's bass heard when its level moves by `shiftDb` from the reference (1 when audibility is off). */
    double audibleAt (int band, double shiftDb, double spreadDb, bool enabled) const;

    double levelDependence = 0.0;       // 0..1, drives the warning and the score: the mean against the "red" value
    double levelMeanDb = 0.0;           // mean of that difference over every system and subwoofer level, in dB
    double levelDeviationDb = 0.0;      // the largest one, signed: negative when the bass falls short
    double levelScoredDb = 0.0;         // the difference behind the level dependence's score (its worst band and case)
    int levelScenarios = 0;             // how many system x subwoofer-level cases were rated

    // LFE as heard (+10 dB) against the screen channels, 20-120 Hz
    double lfeBalanceDb = 0.0;          // positive: the LFE is the louder of the two
    double lfeShare = 0.0;              // 0..1, part of the bass energy carried by the LFE
    double downmixChangeDb = 0.0;       // bass left in the stereo downmix, against the reference

    // LFE (as heard) and screen sum both active in the same band
    struct Overlap
    {
        double screenDb = -200.0, lfeDb = -200.0;   // RMS level in the band, dBFS
        double amount = 0.0;                        // 0..1; 1: equal levels
    };

    std::array<Overlap, 3> overlap;

    // Bass of the screen channels in opposition of phase: what any sum of
    // them loses (subwoofers fed by L + R, mono, a phone), against the same
    // channels with their cancellations left out (in-phase sums kept). Per
    // band, dB (0 or less); the worst band, its centre frequency, and the
    // pair behind it (0: L / R, 1: L / C, 2: C / R).
    std::array<double, ChainResult::numBands> antiphaseDb {};
    double antiphaseWorstDb = 0.0, antiphaseWorstHz = 0.0;
    int antiphasePair = -1;

    // Other systems (venues, not cinemas), rated electrically against the mix
    // with its cancellations left out, so that an opposition of phase counts.
    // They count in the score only when ticked in Room Sim.
    std::vector<ChainResult> others;
};

class PlaybackSimulator
{
public:
    static constexpr double lfeInBandGainDb = 10.0;     // SMPTE RP 200
    // Measurement uncertainty of one band reading, 1 sigma (measured: the time-domain
    // reference test, tests/EngineTests.cpp timedomain, docs "Ce qui est verifie"), the
    // level read on the window being played: 1.33 dB at 20-30 Hz, 0.83 dB at most from 30
    // to 120 Hz (rounded up). For the absolute level (audibility), the calibration adds
    // 0.12 dB (measured, RP 200 tone).
    static constexpr double measurementUncertaintyDb[4] = { 1.35, 0.85, 0.85, 0.85 };
    static constexpr double calibrationUncertaintyDb = 0.12;
    // Expanded uncertainty U = k u, coverage factor k = 2 (about 95 %; JCGM 100:2008, GUM 6.3)
    static constexpr double coverageFactor = 2.0;
    static double expandedUncertaintyDb (int band, bool absoluteLevel);
    static constexpr double changeLimitDb = 24.0;       // larger differences all count the same
    // How strict the rating is: the level difference a band may show before it
    // starts to count, each from SMPTE ST 202: Soft 3 dB (third-octave tolerance
    // of a calibrated cinema, 6.3), Medium 2 dB (the same for octave bands, note
    // to 6.3), Strong 1 dB (level match of the screen channels, A.8).
    enum class Level { soft, medium, strong };

    static constexpr double toleranceDb (Level level)
    {
        return level == Level::soft ? 3.0 : (level == Level::medium ? 2.0 : 1.0);
    }

    // Correlation from which the phase alert fires, for the same three levels
    static constexpr double alertThreshold (Level level)
    {
        return level == Level::soft ? 0.90 : (level == Level::medium ? 0.75 : 0.50);
    }
    static constexpr double overlapWindowDb = 10.0;     // levels further apart than this do not overlap
    // Opposition of phase on the screen: a loss beyond this, when the screen is summed, lights its corner
    // (hypothesis: half the power, about the step at which a change of bass level is plainly heard)
    static constexpr double antiphaseWarningDb = 3.0;
    static constexpr double balanceWarningDb = 6.0;     // LFE this far above the screen: the bass then follows each room's subwoofer level

    // What losing the LFE costs in a stereo downmix depends on frequency: the
    // downmix is judged only on the bass a conforming cinema is sure to play.
    // SMPTE RP 2096-1 (6, 8.6) allows the LFE channel a high-pass under 25 Hz,
    // 12 dB/octave: a band counts by |H|^2 of that filter (second-order
    // Butterworth), 29 % at 20 Hz, 50 % at 25 Hz, 87 % at 40 Hz, 97 % at 60 Hz.
    static constexpr double infraHighPassHz = 25.0;
    static constexpr int infraHighPassOrder = 2;

    // The level dependence, rated like a playback system, enters the score with this weight (1: as any risk)
    static constexpr double levelDependenceWeight = 1.0;

    // Rating bands and, for each, the level change that doubles loudness around
    // 80 phon (ISO 226:2023, at 25, 40, 70 and 100 Hz); the score uses
    // loudnessDoublingDb at the band's real level.
    static constexpr double bandLimits[ChainResult::numBands + 1] = { 20.0, 30.0, 60.0, 90.0, 120.0 };
    static constexpr double doublingDb[ChainResult::numBands] = { 5.0, 5.5, 6.4, 6.9 };

    // The cinema subwoofer off its place: 2.5 and 5 ms early or late. At the top of
    // the LFE band (100 Hz, T = 10 ms) 2.5 ms is T/4 and 5 ms T/2, the offset that
    // Mouterde et al. (AES 2024) found rated worst (maximum loss at the crossover);
    // T/6 was still rated good. Every plausible system counts fully: the score is
    // the worst case (relevance 1, no weighting of how often a fault occurs).
    static constexpr double delaySteps[5] = { -5.0, -2.5, 0.0, 2.5, 5.0 };
    static constexpr double homeRelevance = 1.0;

    // Level dependence. Each cinema and bass-managed system is tried with its
    // subwoofer 1, 2 and 3 dB too loud and too quiet: the tolerance of a calibrated
    // subwoofer channel (SMPTE ST 202 6.3, RP 2096-1 8.6: 3 dB). Too quiet matters as
    // well: with an LFE louder than the screen and against it, turning the subwoofer
    // down brings the two closer to cancelling. What is rated is the difference from
    // what an unrelated LFE would give, band by band, as a playback system is.
    static constexpr int numLevelSteps = 6;
    static constexpr double levelSteps[numLevelSteps] = { -3.0, -2.0, -1.0, 1.0, 2.0, 3.0 };

    // The dependence is the downmix's penalty as it is (1: no factor added). With all
    // the bass in the LFE the score falls to about 3.
    static constexpr double dependenceCeiling = 1.0;

    static constexpr double speedOfSound = 343.0;       // m/s: a subwoofer 1.7 m further away is 5 ms late

    /** Everything that is a choice rather than a measurement, adjustable at run time (Dev panel). */
    struct Tuning
    {
        std::array<double, 3> toleranceDb { { 3.0, 2.0, 1.0 } };    // Soft, Medium, Strong
        double lateRelevance = 1.0, earlyRelevance = 1.0;           // cinema subwoofer late / early, against 1 on time
        double dependenceCeiling = PlaybackSimulator::dependenceCeiling;
        double infraHighPassHz = PlaybackSimulator::infraHighPassHz;
        int infraHighPassOrder = PlaybackSimulator::infraHighPassOrder;
        double levelDependenceWeight = PlaybackSimulator::levelDependenceWeight;

        // Room Sim: a room's score is the mean seat score (0: the plain mean, as a spatial
        // average over the listening area, SMPTE ST 202 A.3.5), or pulled down by its worst
        // seats: (1 - w) x mean + w x mean of the worst share of seats.
        double roomWorstWeight = 0.0, roomWorstShare = 0.10;

        // Cinema subwoofer with the optional high-pass under 25 Hz (12 dB/octave, SMPTE RP
        // 2096-1 6): allowed in a conforming cinema, so it counts as any other system.
        double highPassRelevance = 1.0;     // unused: the high-passed cinema systems are not simulated

        // Loudness model. false: each band rated by the dB that double its loudness (ISO 226:2023
        // and the sone / phon relation of ISO 532-1). true: the whole bass rated by its loudness in
        // sone, Zwicker method for stationary sounds (ISO 532-1:2017), diffuse field.
        bool zwicker = false;

        // The ear (the default): the playback systems and the downmix heard through the loudness
        // model of Moore et al. 2016 / 2018, the model of ISO 532-3 (core/MooreLoudness): its
        // auditory filters (none under 48 Hz), masking, threshold and time behaviour (a note,
        // then a phrase). Zwicker (above) takes precedence when chosen; with neither, the bands.
        bool moore = true;

        // Room Sim: a dip is heard less than a peak of the same size. A dip of a band
        // counts as a change smaller by this share of the difference between the two
        // detection thresholds (see RoomSimulator::dipAllowanceDb). 0 (default): dips
        // count as peaks, until a peak and a dip threshold measured at the same low
        // frequencies are read (Olive et al. 1997).
        double dipAllowance = 0.0;

        // Listening level: the sound pressure level, in dB(C), that a screen
        // channel gives with the reference signal at -20 dBFS RMS. 85 is the
        // cinema calibration (SMPTE RP 200); dubbing stages and smaller
        // rooms work between 76 and 85.
        double listeningLevelDbC = 85.0;

        // Audibility: bass under the threshold of hearing at the listening
        // level counts for nothing; around the threshold it counts for the
        // share of listeners who hear it.
        bool audibility = true;
        double thresholdSpreadDb = 5.0;     // spread (1 sigma) of individual thresholds at low frequencies
    };

    static constexpr double referenceDbfs = -20.0;      // RMS level of the calibration signal
    static constexpr double bandCentreHz[ChainResult::numBands] = { 25.0, 40.0, 70.0, 100.0 };

    /** ISO 226:2023: sound pressure level of a pure tone at `hz` (20..125) heard at `phon`, and the reverse. */
    static double iso226Spl (double hz, double phon);
    static double iso226Phon (double hz, double splDb);

    /** dB that double (or halve) the loudness of a tone at `hz` heard at `phon`: ISO 226:2023 for
        the phon to dB step, ISO 532-1:2017 for loudness against loudness level (N = 2^((LN - 40) / 10)
        sone from 40 phon, LN = 40 (N + 0.0005)^0.35 below: loudness grows faster near threshold).
        The level is kept within 10..80 phon (ISO 226 is informative below 20 phon). */
    static double loudnessDoublingDb (double hz, double phon);

    // Zwicker model (ISO 532-1): the third-octave bands the analysed bass reaches (25 to 125 Hz)
    static constexpr int numBassThirds = 8;

    /** Which of those third-octave bands `hz` falls in, or -1. */
    static int bassThirdOf (double hz);

    /** Third-octave levels (dB SPL, ISO 532-1 bands, those above 125 Hz silent) of the bass from powers summed
        over the analysis grid weighted by frequency (as the rating bands), each band's weight in `weights`. */
    static std::array<double, 28> bassThirdLevels (const double* powers, const double* weights, double windowSeconds,
                                                   double listeningLevelDbC, double shiftDb = 0.0);

    /** 0 within the loudness change the tolerance gives (toleranceUp / Down, in doublings), 1 at a doubling or halving. */
    /** A change of level in a band, rated: 0 within the tolerance (SMPTE ST 202: a conforming room
        may make it), then what goes beyond, in doublings of loudness at that level (ISO 226 / ISO
        532-1): 1 when the loudness is a doubling (or a halving) past what the tolerance gives.
        Continuous at any level: near threshold, where a few dB already double the loudness, the
        tolerance is kept whole and the penalty rises faster beyond it. */
    static double rateChange (double changeDb, double toleranceDb, double doublingDb);

    /** A band's score: 100 for no change, 50 at the tolerance (SMPTE ST 202: refused under it),
        linear in dB between; beyond, down to 0 at a doubling (or halving) of loudness past the
        tolerance (ISO 226:2023, ISO 532-1). Inside the tolerance the loudness scale makes no
        difference (the change over the tolerance is the same in dB or in doublings). */
    static double bandScore (double changeDb, double toleranceDb, double doublingDb);

    /** The same on the Zwicker loudness of the whole bass (doublings of sone, tolerance in doublings). */
    static double zwickerScore (double sone, double referenceSone, double toleranceUp, double toleranceDown, double& ratio);

    static double zwickerRating (double sone, double referenceSone, double toleranceUp, double toleranceDown, double& ratio);

    /** Loudness (sone, diffuse field) of the reference bass, and the tolerance in doublings of loudness up and down. */
    static double zwickerReference (const double* powers, const double* weights, double windowSeconds, double listeningLevelDbC,
                                    double toleranceDb, double& toleranceUp, double& toleranceDown);

    /** ISO 226:2023 threshold of hearing (Tf, as in ISO 389-7:2019), free field, binaural, 18-25 years: the median listener. */
    static double hearingThresholdDb (double hz);

    /** Share of listeners for whom a band at `splDb`, centred on `hz`, is above threshold:
        thresholds spread normally around the ISO 226 value with `spreadDb` (1 sigma). */
    static double audibleShare (double hz, double splDb, double spreadDb);

    Tuning tuning;

    /** `lfeGainDb`: how much louder than a screen channel the LFE is played, 10 in a cinema, 0 to take it as recorded. */
    Translation compute (const Analysis&, Level level = Level::strong, double lfeGainDb = lfeInBandGainDb) const;

    /** Other systems: how venues often play a mix (electrical, no room). */
    enum OtherSystem { stereoPaNoLfe, surroundPaWithLfe, smallSpeakers, headphones, tvSpeakers, laptop, numOtherSystems };
    static const char* otherSystemName (int);           // English, "Other system: ..."
    static const char* otherSystemDescription (int);
    static const char* otherSystemShortName (int);      // for a tick box

    // The ear's time behaviour (MooreLoudness::Ear): the time since the previous compute(), so
    // that what is heard follows the sound as the ear does. 0 (default): each compute stands
    // alone, the sound as it is now (the integrated measurement, the tests).
    void setEarStep (double seconds) const          { earStep = seconds; }
    void resetEar() const                           { ears.clear(); levelEars.clear(); }

private:
    mutable std::vector<MooreLoudness::Ear> ears;   // [0] the reference, [1 + k] playback system k
    static constexpr size_t levelEarsPerChain = 2 + 2 * numLevelSteps;     // unrelated, system, then moved and expected per level
    mutable std::vector<MooreLoudness::Ear> levelEars;      // [k * levelEarsPerChain + ...]: the subwoofer off its level
    mutable double earStep = 0.0;

    void computeOthers (const Analysis&, Translation&, Level, double lfeGain, const double* approved, double approvedTotal,
                        const double* doubling) const;

public:
};

} // namespace subguard
