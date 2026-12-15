#!/bin/bash
# Compiles the native tools into build/.
#
#   scripts/build_native.sh               all of them
#   scripts/build_native.sh verifier ...  only the named ones
set -euo pipefail
cd "$(dirname "$0")/.."

targets=("$@")
[ ${#targets[@]} -gt 0 ] || targets=(bot_fleet bot_replay verifier generate_orders)

mkdir -p build
for target in "${targets[@]}"; do
    sources=("native/$target.cpp")
    [ "$target" = verifier ] && sources+=(core/src/Hash.cpp)
    echo "[Build] $target"
    g++ -std=c++17 -O2 -pthread -Icore/include "${sources[@]}" -o "build/$target"
done
