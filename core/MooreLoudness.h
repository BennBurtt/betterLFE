// Loudness of time-varying sounds, the model of Moore, Glasberg, Varathanathan &
// Schlittenlacher (2016, Trends in Hearing 20, 1-16), with the time constants of
// Moore et al. (2018, JASA 143, 1504-1513): the model behind ISO 532-3:2023.
// Portable C++17.
//
// Sources, and what was read:
//   - the structure and the equations: Moore et al. 2016 (read in full);
//   - every constant and table (auditory filters, threshold excitation, the
//     transform to specific loudness, the outer and middle ear, the attack and
//     release of the short-term and long-term loudness): the authors' MATLAB
//     code, through its Python translation checked against it (Slaney & Hsiao,
//     github.com/MalcolmSlaney/LoudnessModel, tvl2018.py, BSD 2-clause);
//   - the text of ISO 532-3 itself was not read (only its preview).
//
// The stages, for each ear:
//   1. the sound field to the cochlea: the outer and middle ear (diffuse or
//      free field; the 4097-tap filters of the code, their gain read here at
//      each frequency, 10 Hz to 1.6 kHz);
//   2. the excitation pattern: rounded-exponential auditory filters, one every
//      0.25 Cam from 1.75 Cam (48 Hz) to 39 Cam: no filter is centred below
//      48 Hz (Moore et al. 2016, Jurado & Moore 2010);
//   3. specific loudness from excitation (compressive, with the threshold);
//   4. short-term specific loudness, per filter: attack 22 ms, release 30 ms;
//   5. binaural inhibition (a diotic sound: 1.5 times as loud as in one ear);
//   6. long-term loudness: attack 99 ms, release 751 ms. The loudness of a
//      sound, a note or a phrase, is the maximum of its long-term loudness.

#pragma once

#include <array>
#include <vector>

namespace subguard
{

namespace MooreLoudness
{
    constexpr int numFilters = 150;             // 1.75 .. 39 Cam, every 0.25 Cam
    using Pattern = std::array<double, numFilters>;

    struct Component { double hz, levelDb; };   // a spectral component, dB SPL in the sound field

    double erbHz (double hz);                   // 24.673 (0.004368 f + 1)
    double camToHz (double cam);
    double filterHz (int i);                    // centre of filter i

    /** Outer and middle ear: the gain from the sound field to the cochlea (dB), diffuse or free field. */
    double transferDb (double hz, bool diffuse);

    /** Excitation pattern (dB) of components given at the cochlea. */
    Pattern excitation (const std::vector<Component>& atCochlea, double highestHz = 1e9);

    /** Specific loudness (sone per Cam) of an excitation pattern, one ear. */
    Pattern specificLoudness (const Pattern& excitationDb);

    /** The same through the first `filters` filters only (the others 0): for an excitation that only
        reaches them (the bass through an ExcitationMap). */
    Pattern specificLoudness (const Pattern& excitationDb, int filters);

    /** Instantaneous specific loudness of components in the sound field, one ear. */
    Pattern instantaneous (const std::vector<Component>& soundField, bool diffuse);

    /** The excitation pattern (dB) of components in the sound field (outer and middle ear applied),
        through the filters centred up to `highestHz` (the others left at -100 dB). */
    Pattern excitationOf (const std::vector<Component>& soundField, bool diffuse, double highestHz = 1e9);

    /** The excitation as a linear map of the components' intensities: the filters shaped once (their
        level-dependent lower slopes set by `shapes`, components in the sound field), then any
        intensities at the same frequencies read through them. Used for sounds close to the shapes
        (the same system with its subwoofer 1 to 3 dB off): the filter shapes are those of the
        system as it plays, as for the tolerance shifts. All components are kept (excitationOf
        leaves out those 60 dB under the strongest, which add nothing that counts). */
    struct ExcitationMap
    {
        std::vector<double> hz;                         // the components
        int filters = 0;                                // filters 0 .. filters - 1 are mapped, the others get -100 dB
        std::vector<double> w;                          // [filter * hz.size() + component]: filter weight x outer / middle ear gain
    };

    ExcitationMap excitationMap (const std::vector<Component>& shapes, bool diffuse, double highestHz = 1e9);

    /** The excitation (dB) of intensities (linear, sound field, 10^(dB/10)) at the map's components. */
    Pattern excitationFrom (const ExcitationMap&, const std::vector<double>& intensities);

    /** For the bass analysed (20-120 Hz): filters centred above 1 kHz get nothing that counts from it
        (more than 80 dB down on their lower skirts). */
    constexpr double bassHighestFilterHz = 1000.0;

    /** Partial loudness (sone, diotic) of a target heard in a background: Moore, Glasberg & Baer
        1997 (eqs. 3.73 to 3.80 of D. Ward, PhD thesis, Birmingham City University 2017, which
        reproduces them): the auditory filters shaped by the whole mix; the masked threshold
        E_ThM = k E_mask + E_ThQ, with k the signal-to-noise ratio at threshold at the output of
        the filter (Ward's polynomial fit of Moore et al.'s figure, eq. 3.76); the total specific
        loudness of the mix partitioned between target and background (eqs. 3.77 to 3.80, the
        last two with the compressive exponent 0.2 of ANSI S3.4-2007). Levels in the sound field;
        `mix` is what is heard (target and background together, as they sum), `background` what
        remains without the target. A target is heard when its partial loudness reaches the
        loudness at threshold, 0.003 sone (Moore 2014, Trends in Hearing 18). */
    double partialLoudness (const std::vector<Component>& mix, const std::vector<Component>& background, bool diffuse,
                            double targetShiftDb = 0.0);
    constexpr double thresholdSone = 0.003;

    /** k of the masked threshold, dB (Ward eq. 3.76; -3.01 dB above 1 kHz). */
    double maskingKDb (double hz);

    /** The excitation at threshold of filter i (dB), and its specific loudness at an excitation, and the inverse. */
    double thresholdDb (int filter);
    double specificAt (int filter, double excitationDb);
    double excitationFor (int filter, double specific);

    /** Loudness (sone) of the same specific loudness at both ears (a diotic sound), after binaural inhibition. */
    double dioticLoudness (const Pattern& specific);

    /** Loudness level (phon) of a loudness, and the inverse: the 1 kHz frontal tone as loud (the definition of the phon). */
    double phonOf (double sone);
    double soneOf (double phon);

    /** The ear following a sound in time: short-term specific loudness, then long-term loudness. */
    struct Ear
    {
        static constexpr double stAttack = 0.045, stRelease = 0.033;    // per 1 ms (22 and 30 ms)
        static constexpr double ltAttack = 0.01, ltRelease = 0.00133;   // per 1 ms (99 and 751 ms)

        /** One step of `seconds`: returns the long-term loudness (sone, diotic). `seconds` 0: no history, the sound as it is now. */
        double step (const Pattern& instantaneousSpecific, double seconds);
        void reset()            { primed = false; }

        bool primed = false;
        Pattern shortTerm {};
        double longTerm = 0.0, shortTermLoudness = 0.0;
    };
}

} // namespace subguard
