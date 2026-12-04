#!/usr/bin/env bash
# Builds and runs the test suite on this machine.
#
# Usage: compiler/test.sh [options] [filter...]
#   filter        run only tests whose name or file contains the text (e.g. "zip", "test_cli")
#   --debug       run under AddressSanitizer + UBSan (slower, catches memory errors)
#   --no-ffmpeg   build without FFmpeg (media tests are skipped)
#   --docker      run the tests inside the Docker build instead (compiler/build.sh)
#   -l, --list    list the tests and exit
#   -v, --verbose show every test, not only a summary per file
set -uo pipefail

COMPILER_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(dirname "$COMPILER_DIR")"
# shellcheck source=lib.sh
. "$COMPILER_DIR/lib.sh"

build_type="Release"
sanitize="OFF"
no_ffmpeg="OFF"
list_only=0
show_all=0
filters=()

for arg in "$@"; do
    case "$arg" in
        --debug) build_type="Debug"; sanitize="ON" ;;
        --no-ffmpeg) no_ffmpeg="ON" ;;
        --docker) exec "$COMPILER_DIR/build.sh" ;;
        -l|--list) list_only=1 ;;
        -v|--verbose) show_all=1 ;;
        -h|--help) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        -*) fail "Unknown option: $arg (see --help)"; exit 2 ;;
        *) filters+=("$arg") ;;
    esac
done

suffix=""
[[ "$sanitize" == "ON" ]] && suffix="-asan"
[[ "$no_ffmpeg" == "ON" ]] && suffix="${suffix}-noffmpeg"
cmake_dir="$ROOT_DIR/build/cmake-test${suffix}"
generator=()
command -v ninja >/dev/null 2>&1 && generator=(-G Ninja)

total_start="$(date +%s.%N)"
mode_text="$build_type"
[[ "$sanitize" == "ON" ]] && mode_text="Debug · ASan + UBSan"
[[ "$no_ffmpeg" == "ON" ]] && mode_text="$mode_text · no FFmpeg"
banner "file-probe tests" "$mode_text${filters[*]:+ · filter: ${filters[*]}}"

STEP_TOTAL=2
run_step "Configuring CMake" cmake -S "$COMPILER_DIR" -B "$cmake_dir" "${generator[@]}" \
    -DCMAKE_BUILD_TYPE="$build_type" \
    -DFILE_PROBE_SANITIZE="$sanitize" \
    -DFILE_PROBE_NO_FFMPEG="$no_ffmpeg" \
    -DFILE_PROBE_BUILD_TESTS=ON
run_step "Compiling tests" cmake --build "$cmake_dir" --parallel

runner="$cmake_dir/file-probe-tests"

if [[ "$list_only" -eq 1 ]]; then
    echo
    current=""
    while read -r file name; do
        if [[ "$file" != "$current" ]]; then
            current="$file"
            echo "  ${C_CYAN}${C_BOLD}${file%.cpp}${C_RESET}"
        fi
        echo "    ${C_DIM}•${C_RESET} $name"
    done < <("$runner" --list "${filters[@]}")
    echo
    exit 0
fi

echo
echo "  ${C_BOLD}Running tests${C_RESET}"
echo

# ------------------------------------------------------------------ pretty-print runner output
group=""
group_ok=0
group_fail=0
group_skip=0
group_details=()
pending_details=()  # failure details are printed by the runner before the test name
skip_reason=""
summary=""
timeout_line=""
runner_exit=1  # replaced by the runner's real exit code (last line of its output)

flush_group() {
    [[ -z "$group" ]] && return
    local label="${group#test_}"
    label="${label%.cpp}"
    local counts="${C_DIM}${group_ok} passed${C_RESET}"
    [[ $group_skip -gt 0 ]] && counts="$counts${C_DIM}, ${C_RESET}${C_YELLOW}${group_skip} skipped${C_RESET}"
    if [[ $group_fail -gt 0 ]]; then
        printf "  %s✖%s %s%-12s%s %s%d failed%s%s, %s\n" "$C_RED" "$C_RESET" "$C_BOLD" "$label" "$C_RESET" "$C_RED" "$group_fail" "$C_RESET" "" "$counts"
    elif [[ "$show_all" -eq 0 ]]; then
        printf "  %s✔%s %-12s %s\n" "$C_GREEN" "$C_RESET" "$label" "$counts"
    fi
    if [[ ${#group_details[@]} -gt 0 ]]; then
        printf "%s\n" "${group_details[@]}"
    fi
    group_ok=0; group_fail=0; group_skip=0; group_details=()
}

start_group() {
    flush_group
    group="$1"
    if [[ "$show_all" -eq 1 ]]; then
        local label="${group#test_}"
        echo "  ${C_CYAN}${C_BOLD}${label%.cpp}${C_RESET}"
    fi
}

while IFS= read -r line; do
    case "$line" in
        test_*.cpp|*.cpp)
            start_group "$line" ;;
        "  ok    "*)
            pending_details=()
            group_ok=$((group_ok + 1))
            [[ "$show_all" -eq 1 ]] && echo "    ${C_GREEN}✔${C_RESET} ${line#  ok    }" ;;
        "  FAIL  "*)
            group_fail=$((group_fail + 1))
            group_details+=("    ${C_RED}✖ ${C_BOLD}${line#  FAIL  }${C_RESET}")
            group_details+=("${pending_details[@]}")
            pending_details=() ;;
        "  skip  "*)
            pending_details=()
            group_skip=$((group_skip + 1))
            [[ "$show_all" -eq 1 ]] && echo "    ${C_YELLOW}○${C_RESET} ${line#  skip  } ${C_DIM}(${skip_reason})${C_RESET}"
            skip_reason="" ;;
        "      skipped: "*)
            skip_reason="${line#      skipped: }" ;;
        "      FAIL "*)
            location="${line#      FAIL }"
            pending_details+=("      ${C_RED}${location#"$ROOT_DIR"/}${C_RESET}") ;;
        "        "*)
            pending_details+=("        ${C_DIM}${line#        }${C_RESET}") ;;
        *"TIMEOUT"*)
            timeout_line="$line" ;;
        [0-9]*" tests, "*)
            summary="$line" ;;
        __exit=*)
            runner_exit="${line#__exit=}" ;;
        "") ;;
        *)
            group_details+=("      ${C_DIM}${line}${C_RESET}") ;;
    esac
done < <("$runner" "${filters[@]}" 2>&1; echo "__exit=$?")

flush_group

if [[ -n "$timeout_line" ]]; then
    echo
    fail "${timeout_line#*TIMEOUT: }"
fi

# ------------------------------------------------------------------ CLI smoke tests (ctest)
cli_status=0
if [[ ${#filters[@]} -eq 0 ]]; then
    echo
    STEP_INDEX=0
    STEP_TOTAL=1
    if ! (run_step "CLI smoke tests" ctest --test-dir "$cmake_dir" --output-on-failure -E unit-tests); then
        cli_status=1
    fi
fi

# ------------------------------------------------------------------ summary
echo
tests_run="$(sed -n 's/^\([0-9]*\) tests.*/\1/p' <<<"$summary")"
checks="$(sed -n 's/.* \([0-9]*\) checks.*/\1/p' <<<"$summary")"
failures="$(sed -n 's/.* \([0-9]*\) failures.*/\1/p' <<<"$summary")"
skipped="$(sed -n 's/.* \([0-9]*\) skipped.*/\1/p' <<<"$summary")"
runtime="$(sed -n 's/.*(\([0-9]* ms\)).*/\1/p' <<<"$summary")"

detail "Tests" "${C_BOLD}${tests_run:-?}${C_RESET} run${skipped:+, ${C_YELLOW}${skipped} skipped${C_RESET}}"
detail "Checks" "${checks:-?} ${C_DIM}(${runtime:-?})${C_RESET}"
if [[ "${failures:-1}" == "0" && "$runner_exit" == "0" ]]; then
    detail "Failures" "${C_GREEN}0${C_RESET}"
else
    detail "Failures" "${C_RED}${C_BOLD}${failures:-?}${C_RESET}"
fi
[[ "$sanitize" == "ON" ]] && detail "Sanitizers" "${C_GREEN}no memory or UB errors reported${C_RESET}"
echo

if [[ "$runner_exit" == "0" && "$cli_status" -eq 0 ]]; then
    success "All tests passed in $(elapsed "$total_start")"
    echo
    exit 0
fi
fail "Tests failed after $(elapsed "$total_start")"
[[ "$sanitize" == "ON" && -z "$summary" ]] && warn "The runner crashed - rerun with: $runner"
echo
exit 1
