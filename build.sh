#!/usr/bin/env bash
# shortcut for compiler/build.sh (see compiler/build.sh --help)
exec "$(dirname "$0")/compiler/build.sh" "$@"
