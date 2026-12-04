#!/usr/bin/env bash
# Builds file-probe. The final binary is written to <project>/build/file-probe.
#
# Usage: compiler/build.sh [options]
#   (default)     build inside Docker (compiler/Dockerfile)
#   --local       build on this machine with CMake instead of Docker
#   --debug       debug build with AddressSanitizer + UBSan
#   --no-ffmpeg   build without FFmpeg (no audio/video details)
#   --no-test     skip unit tests
#   --install     install build/file-probe to /usr/local/bin afterwards (uses sudo)
#   -v, --verbose show the full compiler / Docker output
set -uo pipefail

COMPILER_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(dirname "$COMPILER_DIR")"
OUT_DIR="$ROOT_DIR/build"
# shellcheck source=lib.sh
. "$COMPILER_DIR/lib.sh"

mode="docker"
build_type="Release"
sanitize="OFF"
no_ffmpeg="OFF"
tests="ON"
install=0

for arg in "$@"; do
    case "$arg" in
        --local) mode="local" ;;
        --docker) mode="docker" ;;
        --debug) build_type="Debug"; sanitize="ON" ;;
        --no-ffmpeg) no_ffmpeg="ON" ;;
        --no-test) tests="OFF" ;;
        --install) install=1 ;;
        -v|--verbose) VERBOSE=1 ;;
        -h|--help) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) fail "Unknown option: $arg (see --help)"; exit 2 ;;
    esac
done

total_start="$(date +%s.%N)"
version="$(sed -n 's/^project(file-probe VERSION \([0-9.]*\).*/\1/p' "$COMPILER_DIR/CMakeLists.txt")"

# Match the host's Ubuntu release so the binary links against the same FFmpeg libraries.
ubuntu_version="26.04"
if [[ -r /etc/os-release ]]; then
    # shellcheck disable=SC1091
    . /etc/os-release
    if [[ "${ID:-}" == "ubuntu" && -n "${VERSION_ID:-}" ]]; then
        ubuntu_version="$VERSION_ID"
    fi
fi

banner "file-probe ${version} build" "$( [[ $mode == docker ]] && echo "Docker · ubuntu:${ubuntu_version}" || echo "local · CMake" ) · ${build_type}"
detail "Output" "$OUT_DIR/file-probe"
detail "FFmpeg" "$( [[ $no_ffmpeg == ON ]] && echo "${C_YELLOW}disabled${C_RESET}" || echo "${C_GREEN}enabled${C_RESET}" )"
detail "Sanitizers" "$( [[ $sanitize == ON ]] && echo "${C_YELLOW}ASan + UBSan${C_RESET}" || echo "off" )"
detail "Tests" "$( [[ $tests == ON ]] && echo "${C_GREEN}on${C_RESET}" || echo "${C_YELLOW}skipped${C_RESET}" )"
echo

mkdir -p "$OUT_DIR"

if [[ "$mode" == "docker" ]]; then
    if ! command -v docker >/dev/null 2>&1; then
        fail "Docker is not installed. Use --local to build with CMake on this machine."
        exit 1
    fi
    if ! docker info >/dev/null 2>&1; then
        fail "Cannot talk to the Docker daemon (is it running, are you in the docker group?)."
        exit 1
    fi

    STEP_TOTAL=$((1 + install))
    run_step "Compiling$( [[ $tests == ON ]] && echo ", testing" ) and exporting in Docker" \
        docker buildx build --progress=plain \
            --file "$COMPILER_DIR/Dockerfile" \
            --target export \
            --build-arg UBUNTU_VERSION="$ubuntu_version" \
            --build-arg BUILD_TYPE="$build_type" \
            --build-arg SANITIZE="$sanitize" \
            --build-arg NO_FFMPEG="$no_ffmpeg" \
            --build-arg RUN_TESTS="$tests" \
            --output "type=local,dest=$OUT_DIR" \
            "$ROOT_DIR"
    build_log="$LAST_LOG"
else
    generator=()
    command -v ninja >/dev/null 2>&1 && generator=(-G Ninja)
    cmake_dir="$OUT_DIR/cmake"

    [[ "$tests" == "ON" ]] && STEP_TOTAL=$((3 + install + 1)) || STEP_TOTAL=$((3 + install))
    run_step "Configuring CMake" cmake -S "$COMPILER_DIR" -B "$cmake_dir" "${generator[@]}" \
        -DCMAKE_BUILD_TYPE="$build_type" \
        -DFILE_PROBE_SANITIZE="$sanitize" \
        -DFILE_PROBE_NO_FFMPEG="$no_ffmpeg" \
        -DFILE_PROBE_BUILD_TESTS="$tests"
    run_step "Compiling" cmake --build "$cmake_dir" --parallel
    if [[ "$tests" == "ON" ]]; then
        run_step "Running tests" ctest --test-dir "$cmake_dir" --output-on-failure
    fi
    build_log="$LAST_LOG"
    run_step "Copying binary to build/" install -m755 "$cmake_dir/file-probe" "$OUT_DIR/file-probe"
fi

chmod +x "$OUT_DIR/file-probe"

if [[ "$install" -eq 1 ]]; then
    run_step "Installing to /usr/local/bin" sudo install -Dm755 "$OUT_DIR/file-probe" /usr/local/bin/file-probe
fi

# ------------------------------------------------------------------ summary
echo
size="$(stat -c %s "$OUT_DIR/file-probe")"
detail "Binary" "${C_BOLD}$OUT_DIR/file-probe${C_RESET} ${C_DIM}($(human_size "$size"))${C_RESET}"
if [[ "$tests" == "ON" ]]; then
    unit="$(grep -ao '[0-9]* tests, [0-9]* checks, [0-9]* failures' "$build_log" | tail -1)"
    ctest_line="$(grep -ao '[0-9]*% tests passed.*' "$build_log" | tail -1)"
    detail "Tests" "${C_GREEN}${ctest_line:-passed}${C_RESET}${unit:+ ${C_DIM}(${unit})${C_RESET}}"
fi
if run_output="$("$OUT_DIR/file-probe" --version 2>/dev/null)"; then
    detail "Version" "$(echo "$run_output" | head -1 | sed 's/^file-probe //')  ${C_DIM}$(echo "$run_output" | sed -n 2p)${C_RESET}"
else
    warn "The binary does not run on this machine (built for a different system)."
fi
[[ "$install" -eq 1 ]] && detail "Installed" "/usr/local/bin/file-probe"
echo
success "Build finished in $(elapsed "$total_start")"
echo
rm -f "$build_log" 2>/dev/null || true
