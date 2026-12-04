# File probe
Command-line utility that shows detailed information about files and directories.

## Preview
![file-probe preview](.github/assets/preview.png)

## Features
- **Content-based type detection** (magic bytes, ~150 formats) with MIME type and a warning when the extension does not match the content
- **Filesystem metadata**: permissions incl. octal and setuid/setgid/sticky, owner/group, your own access rights, modification/access/change/**creation** time, inode, hard links, filesystem and mount point, file attributes (immutable, append-only...), extended attributes and ACLs, sparse files
- **Checksums**: MD5, SHA-1 and SHA-256 in a single pass, with `--verify` to compare against a known checksum
- **Text**: encoding (ASCII, UTF-8, UTF-16/32, BOM, legacy 8-bit), line endings, lines, words, characters, longest line, trailing whitespace
- **Images**: resolution, channels, bit depth and EXIF (camera, lens, exposure, aperture, ISO, date taken, orientation, GPS)
- **Audio/video** (via FFmpeg): container, duration, bitrate, chapters, tags and every stream (codec, profile, resolution, frame rate, sample rate, channels, language)
- **Archives**: ZIP/ZIP64 (entries, uncompressed size, compression ratio, encryption), tar, gzip
- **PDF** (version, encryption, page count) and **ELF binaries** (architecture, PIE/static/dynamic, interpreter, needed libraries, stripped, build ID)
- **Directories**: recursive size (hard links counted once), allocated size, file and directory counts, newest and oldest file, largest files, breakdown by extension
- Symlink chains and broken links, FIFOs, sockets and devices (never opened, so they can't block the program)
- Text or JSON output, several paths in one run, colours only when writing to a terminal (`NO_COLOR` is respected)

## Usage
```bash
file-probe [options] <path>...
```
Installed packages and `compiler/build.sh --install` also provide the short alias `fp` and a manual page (`man file-probe`).
By default a short overview is printed (general info, content type and size, permissions, your access,
modification/creation time and allocated size). Use `-e` / `--extended` for everything else.
| Option | Description |
|---|---|
| `-e`, `--extended` | Show all details: checksums, content analysis, full filesystem info, directory scan |
| `-j`, `--json` | Machine-readable JSON output (an array when several paths are given) |
| `--pretty` | Indented JSON (implies `--json`) |
| `--color[=auto\|always\|never]`, `--no-color` | Colour control |
| `--hash=md5,sha1,sha256,all,none` | Checksums to compute (default `sha256` with `--extended`; works without it too) |
| `--no-hash` | Skip checksums (fast for large files) |
| `--verify=HASH` | Verify the file against an MD5/SHA-1/SHA-256 checksum |
| `-n`, `--top=N` | Number of largest files to list for directories (default 5) |
| `-d`, `--max-depth=N` | Limit directory recursion |
| `--no-content` | Skip content analysis (text stats, media, EXIF, archives) |
| `-V`, `--version` | Show the version |
Exit status: `0` success, `1` a path does not exist or verification failed, `2` usage error.

### Examples
```bash
file-probe photo.jpg                          # short overview
file-probe -e photo.jpg                       # EXIF, resolution, checksum...
file-probe --hash=all --verify=<sha256> image.iso
file-probe -e -n 10 ~/Downloads               # 10 largest files in a directory
file-probe -e --json *.mp4 | jq '.[].media.durationSeconds'
```

## Build
Everything needed for building lives in [`compiler/`](compiler) (CMake project, Dockerfile and scripts).
The final binary is always written to `build/file-probe`.

### In Docker (default)
Requires only Docker with buildx. The image matches your Ubuntu release, so the binary links
against the same FFmpeg libraries as your system.
```bash
git clone git@github.com:lukasbecvar/file-probe.git
cd file-probe
compiler/build.sh               # build + tests in Docker -> build/file-probe
compiler/build.sh --install     # ... and install to /usr/local (binary, alias fp, man page; sudo)
compiler/clean.sh               # remove build/
```

### Locally with CMake
Requires a C++17 compiler (GCC 9+ / Clang 10+), CMake 3.16+, pkg-config and the FFmpeg development
libraries: `sudo apt install g++ cmake ninja-build pkg-config libavformat-dev libavcodec-dev libavutil-dev`
```bash
compiler/build.sh --local
# or by hand:
cmake -S compiler -B build/cmake -G Ninja && cmake --build build/cmake && ctest --test-dir build/cmake
```

### Build options
| `compiler/build.sh` option | Description |
|---|---|
| `--local` | Build on this machine instead of Docker |
| `--static` | Fully static x86_64 binary for any Linux distribution (Alpine + static FFmpeg) -> `build/file-probe-linux-x86_64` |
| `--debug` | Debug build with AddressSanitizer + UBSan |
| `--no-ffmpeg` | Build without FFmpeg (no audio/video details) |
| `--no-test` | Skip unit tests |
| `--install` | Install `build/file-probe`, the `fp` alias and the man page to `/usr/local` (uses sudo) |
| `-v`, `--verbose` | Show full compiler / Docker output |

### Tests
```bash
./test.sh                 # build + run all tests with a per-module summary
./test.sh -v              # show every test
./test.sh zip exif        # only tests matching "zip" or "exif"
./test.sh --debug         # under AddressSanitizer + UBSan
./test.sh --no-ffmpeg     # build without FFmpeg (media tests are skipped)
./test.sh --list          # list all tests
```
The suite (`tests/`, ~100 tests) covers hashes against reference vectors, UTF-8/encoding handling,
magic-byte detection, image/EXIF, ZIP/tar/gzip/PDF/ELF parsers, FFmpeg probing, the collector,
directory scanning, text/JSON rendering (JSON is validated), the CLI end to end (exit codes, output)
and randomly corrupted files fed through every parser. The `tests` workflow runs it on every push.
`./build.sh`, `./clean.sh` and `./test.sh` in the project root are shortcuts for the scripts in `compiler/`.

### Packages
`compiler/package.sh deb|rpm [version]` builds, tests and packages for the distribution it runs on;
packages are written to `build/packages/`.

## Releases
Every push to any branch runs the **tests** workflow (normal, sanitizer, no-FFmpeg and static musl builds).
Publishing a GitHub release runs three workflows that attach files to the release:
- **build-binary** – fully static `file-probe-<version>-linux-x86_64` (works on any 64-bit Linux)
- **build-deb** – `.deb` packages for Ubuntu 24.04, Ubuntu 26.04 and Debian 13
- **build-rpm** – `.rpm` package for the latest Fedora
Every file comes with a `.sha256` checksum. The version is taken from the release tag (`v2.1.0` -> `2.1.0`).

## License
This software is licensed under the [MIT license](LICENSE).
