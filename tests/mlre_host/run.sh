#!/usr/bin/env bash
# Host test for the mlre tape engine (src/deluge/processing/mlre), built against stub headers.
# On macOS the Command Line Tools' own libc++ headers are incomplete, so point at an SDK's copy explicitly.
set -eu
cd "$(dirname "$0")"
ROOT=../../src/deluge
EXTRA=()
if [ "$(uname)" = "Darwin" ]; then
	SDK="$(ls -d /Library/Developer/CommandLineTools/SDKs/MacOSX*.sdk | sort -V | tail -1)"
	EXTRA=(-nostdinc++ -isystem "$SDK/usr/include/c++/v1" -isysroot "$SDK")
fi
OUT="${TMPDIR:-/tmp}/mlre_host_test"
clang++ -std=c++20 -O1 -Wall -Wextra "${EXTRA[@]}" -Istub -I"$ROOT" test.cpp "$ROOT/processing/mlre/mlre_engine.cpp" -o "$OUT"
"$OUT"
