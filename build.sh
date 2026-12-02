#!/usr/bin/env bash
# Builds Tilt on macOS or Linux. Needs CMake 3.20+ and a C++17 compiler (Xcode CLT on macOS).
set -e
cd "$(dirname "$0")"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j
./build/tilt_solve
if [ -d build/Tilt.app ]; then
  echo; echo "Built: build/Tilt.app   (run: open build/Tilt.app)"
else
  echo; echo "Built: build/Tilt   (run: ./build/Tilt)"
fi
