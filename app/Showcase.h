// The showcase build (SUBGUARD_SHOWCASE=1, build_showcase.sh): the LFE / LCR analyzer alone, to show
// on screen. The spectrum, the LFE / screen correlation curves, the phase alert and the speakers;
// no score, no playback systems, no Room Sim, log, stage, file analysis, transients or Dev panel,
// and nothing of them worked out (the analysis thread does not run the scoring).
#pragma once

#ifndef SUBGUARD_SHOWCASE
 #define SUBGUARD_SHOWCASE 0
#endif

namespace subguard
{
    constexpr bool showcase = SUBGUARD_SHOWCASE != 0;
}
