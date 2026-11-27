// Loudness of stationary sounds, ISO 532-1:2017, Zwicker method (clause 5,
// DIN 45631:1991), ported from the standard's normative program code
// (Annex A.4, ISO_532-1.c, functions f_corr_third_octave_intensities,
// f_calc_lcbs, f_calc_core_loudness, f_corr_loudness, f_calc_slopes; and
// f_sone_to_phon). Freely published at standards.iso.org/iso/532/-1/ed-1/en.
//
// Input: the 28 one-third-octave band levels (dB SPL) from 25 Hz to 12.5 kHz.
// Output: the total loudness N (sone) and, if asked, the specific loudness
// over 24 Bark in 0.1 Bark steps (sone/Bark).
//
// Checked against Annex B.2 (test signal 1): see tests/EngineTests.cpp.
//
// Note: ISO 532-1 keeps the equal-loudness corrections of ISO 226:1987 (its
// introduction says so, for continuity), not those of ISO 226:2023. Below
// 90 Hz the lowest critical band holds every third-octave band from 25 to
// 80 Hz: the model gives one loudness for all of them.

#pragma once

#include <array>

namespace subguard
{

struct Loudness532
{
    static constexpr int numThirdOctaves = 28;      // 25 Hz .. 12.5 kHz
    static constexpr int numBark = 240;             // 0.1 .. 24 Bark

    static const std::array<double, numThirdOctaves>& centreHz();

    /** Total loudness (sone) of a stationary sound from its third-octave levels (dB SPL).
        diffuse: the sound field is diffuse (D), else free and frontal (F). */
    static double loudness (const std::array<double, numThirdOctaves>& levelsDb, bool diffuse,
                            std::array<double, numBark>* specific = nullptr);

    /** Loudness level (phon) of a loudness (sone), as the standard's program converts it. */
    static double phonOf (double sone);
};

} // namespace subguard
