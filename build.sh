#!/usr/bin/env bash
# Clean build of file-probe in the project directory (nothing is installed).
#
# Usage: ./build.sh [--no-ffmpeg] [--debug] [--no-test]
set -euo pipefail

cd "$(dirname "$0")"

make_args=()
target="all"
run_tests=1

for arg in "$@"; do
    case "$arg" in
        --no-ffmpeg) make_args+=("NO_FFMPEG=1") ;;
        --debug) target="debug" ;;
        --no-test) run_tests=0 ;;
        -h|--help)
            echo "Usage: $0 [--no-ffmpeg] [--debug] [--no-test]"
            echo "  --no-ffmpeg  build without FFmpeg (no audio/video details)"
            echo "  --debug      build ./file-probe-debug with AddressSanitizer + UBSan"
            echo "  --no-test    skip unit tests"
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 2
            ;;
    esac
done

jobs="$(nproc 2>/dev/null || echo 4)"

echo "==> Cleaning"
make clean >/dev/null

echo "==> Building ($target)"
make -j"$jobs" "${make_args[@]}" "$target"

if [[ "$run_tests" -eq 1 && "$target" == "all" ]]; then
    echo "==> Running tests"
    make -j"$jobs" "${make_args[@]}" test
fi

binary="./file-probe"
[[ "$target" == "debug" ]] && binary="./file-probe-debug"

echo "==> Done: $binary"
"$binary" --version
