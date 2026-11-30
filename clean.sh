#!/usr/bin/env bash
# Removes all build artifacts from the project directory.
set -euo pipefail

cd "$(dirname "$0")"

make clean
rm -rf build-asan file-probe-asan

echo "==> Clean"
