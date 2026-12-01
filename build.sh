#!/bin/sh
# Usage: ./build.sh [Release|MinSizeRel|Debug]
set -e
TYPE=${1:-Release}
cmake -S . -B "build-$TYPE" -G Ninja -DCMAKE_BUILD_TYPE="$TYPE"
cmake --build "build-$TYPE"
