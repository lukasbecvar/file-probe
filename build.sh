#!/usr/bin/env bash
# Shortcut for compiler/build.sh (see compiler/build.sh --help).
exec "$(dirname "$0")/compiler/build.sh" "$@"
