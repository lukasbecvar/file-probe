#!/usr/bin/env bash
# Builds file-probe. The final binary is written to build/
#
# Usage: compiler/build.sh [options]
#   (default)     build inside Docker (compiler/Dockerfile) -> build/file-probe
#   --local       build on this machine with CMake instead of Docker
#   --static      fully static x86_64 binary for any Linux (Alpine + static FFmpeg)
#                 -> build/file-probe-linux-x86_64
#   --debug       debug build with AddressSanitizer + UBSan
#   --no-ffmpeg   build without FFmpeg (no audio/video details)
#   --no-test     skip unit tests
#   --install     install build/file-probe (+ alias fp) and its man page to /usr/local afterwards (uses sudo)
#   -v, --verbose show the full compiler / Docker output
#
# Environment: FILE_PROBE_VERSION=2.1.0 overrides the version (release builds set it from the tag)
set -uo pipefail

COMPILER_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(dirname "$COMPILER_DIR")"
OUT_DIR="$ROOT_DIR/build"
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
        --static) mode="static" ;;
        --debug) build_type="Debug"; sanitize="ON" ;;
        --no-ffmpeg) no_ffmpeg="ON" ;;
        --no-test) tests="OFF" ;;
        --install) install=1 ;;
        -v|--verbose) VERBOSE=1 ;;
        -h|--help) sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) fail "Unknown option: $arg (see --help)"; exit 2 ;;
    esac
done

if [[ "$mode" == "static" && ( "$sanitize" == "ON" || "$no_ffmpeg" == "ON" ) ]]; then
    fail "--static cannot be combined with --debug or --no-ffmpeg"
    exit 2
fi
binary="$OUT_DIR/file-probe"
[[ "$mode" == "static" ]] && binary="$OUT_DIR/file-probe-linux-x86_64"

total_start="$(date +%s.%N)"
version="$(sed -n 's/^project(file-probe VERSION \([0-9.]*\).*/\1/p' "$COMPILER_DIR/CMakeLists.txt")"
if [[ -n "${FILE_PROBE_VERSION:-}" ]]; then
    version="${FILE_PROBE_VERSION#v}"
    version="${version//-/\~}"
    if [[ ! "$version" =~ ^[0-9][0-9A-Za-z.+~]*$ ]]; then
        fail "Invalid FILE_PROBE_VERSION: $FILE_PROBE_VERSION"
        exit 2
    fi
fi

# match the host ubuntu release so the binary links against the same ffmpeg libraries
ubuntu_version="26.04"
if [[ -r /etc/os-release ]]; then
    . /etc/os-release
    if [[ "${ID:-}" == "ubuntu" && -n "${VERSION_ID:-}" ]]; then
        ubuntu_version="$VERSION_ID"
    fi
fi

case "$mode" in
    docker) target_text="Docker · ubuntu:${ubuntu_version}" ;;
    static) target_text="Docker · Alpine · fully static x86_64" ;;
    *) target_text="local · CMake" ;;
esac
banner "file-probe ${version} build" "${target_text} · ${build_type}"
detail "Output" "$binary"
detail "FFmpeg" "$( [[ $no_ffmpeg == ON ]] && echo "${C_YELLOW}disabled${C_RESET}" || echo "${C_GREEN}enabled${C_RESET}" )"
detail "Sanitizers" "$( [[ $sanitize == ON ]] && echo "${C_YELLOW}ASan + UBSan${C_RESET}" || echo "off" )"
detail "Tests" "$( [[ $tests == ON ]] && echo "${C_GREEN}on${C_RESET}" || echo "${C_YELLOW}skipped${C_RESET}" )"
echo

mkdir -p "$OUT_DIR"
if [[ "$mode" == "docker" || "$mode" == "static" ]]; then
    if ! command -v docker >/dev/null 2>&1; then
        fail "Docker is not installed. Use --local to build with CMake on this machine."
        exit 1
    fi
    if ! docker info >/dev/null 2>&1; then
        fail "Cannot talk to the Docker daemon (is it running, are you in the docker group?)."
        exit 1
    fi

fi

if [[ "$mode" == "static" ]]; then
    [[ "$install" -eq 1 ]] && warn "--install installs the static binary as /usr/local/bin/file-probe"
    STEP_TOTAL=$((1 + install))
    run_step "Compiling static FFmpeg + file-probe$( [[ $tests == ON ]] && echo ", testing" ) (first run takes a few minutes)" \
        docker buildx build --progress=plain \
            --file "$COMPILER_DIR/Dockerfile.static" \
            --target export \
            --build-arg FILE_PROBE_VERSION="$version" \
            --build-arg RUN_TESTS="$tests" \
            --output "type=local,dest=$OUT_DIR" \
            "$ROOT_DIR"
    build_log="$LAST_LOG"
elif [[ "$mode" == "docker" ]]; then
    STEP_TOTAL=$((1 + install))
    run_step "Compiling$( [[ $tests == ON ]] && echo ", testing" ) and exporting in Docker" \
        docker buildx build --progress=plain \
            --file "$COMPILER_DIR/Dockerfile" \
            --target export \
            --build-arg FILE_PROBE_VERSION="$version" \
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
        -DFILE_PROBE_VERSION="$version" \
        -DFILE_PROBE_SANITIZE="$sanitize" \
        -DFILE_PROBE_NO_FFMPEG="$no_ffmpeg" \
        -DFILE_PROBE_BUILD_TESTS="$tests"
    run_step "Compiling" cmake --build "$cmake_dir" --parallel
    if [[ "$tests" == "ON" ]]; then
        run_step "Running tests" ctest --test-dir "$cmake_dir" --output-on-failure
    fi
    build_log="$LAST_LOG"
    run_step "Copying binary to build/" install -m755 "$cmake_dir/file-probe" "$OUT_DIR/file-probe"
    install -m644 "$cmake_dir/file-probe.1.gz" "$OUT_DIR/file-probe.1.gz"
fi

chmod +x "$binary"
if [[ "$install" -eq 1 ]]; then
    run_step "Installing to /usr/local" sudo sh -c '
        install -Dm755 "$1" /usr/local/bin/file-probe &&
        install -Dm644 "$2" /usr/local/share/man/man1/file-probe.1.gz &&
        ln -sf file-probe /usr/local/bin/fp &&
        ln -sf file-probe.1.gz /usr/local/share/man/man1/fp.1.gz &&
        { command -v mandb >/dev/null 2>&1 && mandb -q /usr/local/share/man || true; }' sh "$binary" "$OUT_DIR/file-probe.1.gz"
fi

# summary
echo
size="$(stat -c %s "$binary")"
detail "Binary" "${C_BOLD}$binary${C_RESET} ${C_DIM}($(human_size "$size"))${C_RESET}"
if [[ "$mode" == "static" ]] && command -v file >/dev/null 2>&1; then
    detail "Linking" "$(file -b "$binary" | grep -o 'statically linked' || echo "${C_YELLOW}dynamic?${C_RESET}")"
fi
if [[ "$tests" == "ON" ]]; then
    unit="$(grep -ao '[0-9]* tests, [0-9]* checks, [0-9]* failures' "$build_log" | tail -1)"
    ctest_line="$(grep -ao '[0-9]*% tests passed.*' "$build_log" | tail -1)"
    detail "Tests" "${C_GREEN}${ctest_line:-passed}${C_RESET}${unit:+ ${C_DIM}(${unit})${C_RESET}}"
fi
if run_output="$("$binary" --version 2>/dev/null)"; then
    detail "Version" "$(echo "$run_output" | head -1 | sed 's/^file-probe //')  ${C_DIM}$(echo "$run_output" | sed -n 2p)${C_RESET}"
else
    warn "The binary does not run on this machine (built for a different system)."
fi
detail "Man page" "$OUT_DIR/file-probe.1.gz ${C_DIM}(preview: man build/file-probe.1.gz)${C_RESET}"
[[ "$install" -eq 1 ]] && detail "Installed" "/usr/local/bin/file-probe (alias fp), man file-probe"
echo
success "Build finished in $(elapsed "$total_start")"
echo
rm -f "$build_log" 2>/dev/null || true
