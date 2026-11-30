#!/bin/bash
# Builds "SubGuard Analyzer.app" on macOS: the LFE / LCR analyzer alone, to show on screen
# (spectrum, LFE / screen correlation, phase alert, speakers). No score, no playback systems,
# no Room Sim, log, stage, transients, file analysis or Dev panel, and nothing of them worked
# out. Its own build folder and its own settings: the full app is not touched.
set -euo pipefail
cd "$(dirname "$0")"

command -v cmake >/dev/null || { echo "CMake is missing: brew install cmake"; exit 1; }

cmake -S . -B build-showcase -DCMAKE_BUILD_TYPE=Release -DSUBGUARD_SHOWCASE=ON
cmake --build build-showcase --config Release -j "$(sysctl -n hw.ncpu)"

APP="$(find build-showcase -name "SubGuard Analyzer.app" -maxdepth 4 | head -1)"
echo
echo "Built: $(pwd)/$APP"
