#!/usr/bin/env bash
# Shortcut for compiler/test.sh (see compiler/test.sh --help).
exec "$(dirname "$0")/compiler/test.sh" "$@"
