#!/usr/bin/env bash
# Shortcut for compiler/clean.sh (see compiler/clean.sh --help).
exec "$(dirname "$0")/compiler/clean.sh" "$@"
