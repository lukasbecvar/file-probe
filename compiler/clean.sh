#!/usr/bin/env bash
# Removes all build output (<project>/build).
#
# Usage: compiler/clean.sh
set -uo pipefail

COMPILER_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(dirname "$COMPILER_DIR")"
OUT_DIR="$ROOT_DIR/build"
# shellcheck source=lib.sh
. "$COMPILER_DIR/lib.sh"

for arg in "$@"; do
    case "$arg" in
        -h|--help) sed -n '2,4p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) fail "Unknown option: $arg (see --help)"; exit 2 ;;
    esac
done

banner "file-probe clean"
start="$(date +%s.%N)"

if [[ -d "$OUT_DIR" ]]; then
    freed="$(du -sb "$OUT_DIR" 2>/dev/null | cut -f1)"
    files="$(find "$OUT_DIR" -type f 2>/dev/null | wc -l)"
    STEP_TOTAL=1
    run_step "Removing build/ (${files} files, $(human_size "${freed:-0}"))" rm -rf "$OUT_DIR"
else
    info "build/ does not exist, nothing to remove"
fi

echo
success "Clean finished in $(elapsed "$start")"
echo
