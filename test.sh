#!/usr/bin/env bash
# shortcut for compiler/test.sh (see compiler/test.sh --help)
exec "$(dirname "$0")/compiler/test.sh" "$@"
