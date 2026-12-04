#!/usr/bin/env bash
# Builds, tests and packages file-probe as .deb or .rpm for the system it runs on.
# Packages are written to <project>/build/packages/. Used by the release workflows.
#
# Usage: compiler/package.sh <deb|rpm> [version]
#   version   e.g. 2.1.0 or v2.1.0 (default: version from CMakeLists.txt)
set -uo pipefail

COMPILER_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(dirname "$COMPILER_DIR")"
# shellcheck source=lib.sh
. "$COMPILER_DIR/lib.sh"

format="${1:-}"
version="${2:-}"

if [[ "$format" != "deb" && "$format" != "rpm" ]]; then
    sed -n '2,7p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
fi

if [[ -z "$version" ]]; then
    version="$(sed -n 's/^project(file-probe VERSION \([0-9.]*\).*/\1/p' "$COMPILER_DIR/CMakeLists.txt")"
fi
# "v2.1.0-rc1" -> "2.1.0~rc1" (valid for both dpkg and rpm, sorts before 2.1.0)
version="${version#v}"
version="${version//-/\~}"
if [[ ! "$version" =~ ^[0-9][0-9A-Za-z.+~]*$ ]]; then
    fail "Invalid version: $version"
    exit 2
fi

distro="unknown"
if [[ -r /etc/os-release ]]; then
    # shellcheck disable=SC1091
    . /etc/os-release
    distro="${ID:-unknown}${VERSION_ID:+$VERSION_ID}"
fi

build_dir="$ROOT_DIR/build/package-$format"
out_dir="$ROOT_DIR/build/packages"
generator=()
command -v ninja >/dev/null 2>&1 && generator=(-G Ninja)

banner "file-probe ${version} ${format} package" "${distro} · $(uname -m)"
STEP_TOTAL=4

rm -rf "$build_dir"
mkdir -p "$out_dir"

run_step "Configuring CMake" cmake -S "$COMPILER_DIR" -B "$build_dir" "${generator[@]}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DFILE_PROBE_VERSION="$version" \
    -DCPACK_RPM_PACKAGE_RELEASE_DIST=ON
run_step "Compiling" cmake --build "$build_dir" --parallel
run_step "Running tests" ctest --test-dir "$build_dir" --output-on-failure
run_step "Creating .${format} package" bash -c "cd '$build_dir' && cpack -G '${format^^}'"

shopt -s nullglob
packages=("$build_dir"/*."$format")
if [[ ${#packages[@]} -eq 0 ]]; then
    fail "cpack produced no .$format file"
    exit 1
fi

echo
for package in "${packages[@]}"; do
    name="$(basename "$package")"
    if [[ "$format" == "deb" ]]; then
        # file-probe_2.1.0_amd64.deb -> file-probe_2.1.0_ubuntu24.04_amd64.deb
        # (dependencies are tied to the distribution release it was built on)
        name="${name%_*}_${distro}_${name##*_}"
    fi
    mv "$package" "$out_dir/$name"
    detail "Package" "${C_BOLD}$out_dir/$name${C_RESET} ${C_DIM}($(human_size "$(stat -c %s "$out_dir/$name")"))${C_RESET}"
    if [[ "$format" == "deb" ]]; then
        detail "Depends" "$(dpkg-deb -f "$out_dir/$name" Depends)"
    else
        detail "Requires" "$(rpm -qp --requires "$out_dir/$name" 2>/dev/null | grep -oE '^libav[a-z]+\.so\.[0-9]+' | sort -u | tr '\n' ' ')"
    fi
done
echo
success "Package ready"
echo
