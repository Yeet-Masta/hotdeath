#!/bin/sh
# Builds the game and runs the engine tests (Linux). Output: build/hotdeath
set -e
cd "$(dirname "$0")"
GEN=""
command -v ninja >/dev/null 2>&1 && GEN="-G Ninja"
cmake -S . -B build $GEN -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
echo "Built build/hotdeath"
