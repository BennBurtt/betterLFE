#!/bin/bash
# Builds "LFE Analyzer.app" on macOS: the LFE / LCR spectrum alone, to show on screen, without
# the SubGUARD name or icon. No score, no correlation, no playback systems, no other window, and
# nothing of them worked out. Its own build folder and its own settings: the full app is not touched.
set -euo pipefail
cd "$(dirname "$0")"

command -v cmake >/dev/null || { echo "CMake is missing: brew install cmake"; exit 1; }

cmake -S . -B build-showcase -DCMAKE_BUILD_TYPE=Release -DSUBGUARD_SHOWCASE=ON
cmake --build build-showcase --config Release -j "$(sysctl -n hw.ncpu)"

APP="$(find build-showcase -name "LFE Analyzer.app" -maxdepth 4 | head -1)"
echo
echo "Built: $(pwd)/$APP"
