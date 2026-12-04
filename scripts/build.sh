#!/usr/bin/env bash
# Build slotfill (library, CLI, tests) and run the test suite.
# Usage: scripts/build.sh [--no-tests]
set -euo pipefail
cd "$(dirname "$0")/.."

cmake -B build -DCMAKE_BUILD_TYPE=Release "$@" \
  $( [ -d deps_cache ] && echo -DDEPS_CACHE_DIR=deps_cache )
cmake --build build -j
ctest --test-dir build --output-on-failure
