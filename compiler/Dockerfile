# syntax=docker/dockerfile:1
#
# Builds file-probe inside a container and exports only the binary and its man page.
# Use compiler/build.sh, or directly (from the project root):
#   docker buildx build -f compiler/Dockerfile --target export --output type=local,dest=build .
#
# The Ubuntu version should match the machine that runs the binary, because it is dynamically linked against that distribution's FFmpeg libraries.
ARG UBUNTU_VERSION=26.04
FROM ubuntu:${UBUNTU_VERSION} AS builder

ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        g++ cmake ninja-build pkg-config \
        libavformat-dev libavcodec-dev libavutil-dev \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY . .

ARG BUILD_TYPE=Release
ARG NO_FFMPEG=OFF
ARG SANITIZE=OFF
ARG RUN_TESTS=ON
ARG FILE_PROBE_VERSION=

RUN cmake -S compiler -B /build -G Ninja \
        -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
        -DFILE_PROBE_NO_FFMPEG="${NO_FFMPEG}" \
        -DFILE_PROBE_SANITIZE="${SANITIZE}" \
        -DFILE_PROBE_BUILD_TESTS="${RUN_TESTS}" \
        ${FILE_PROBE_VERSION:+-DFILE_PROBE_VERSION=${FILE_PROBE_VERSION}} \
 && cmake --build /build \
 && if [ "${RUN_TESTS}" = "ON" ]; then ctest --test-dir /build --output-on-failure; fi \
 && if [ "${BUILD_TYPE}" = "Release" ]; then strip_flag="--strip"; fi \
 && cmake --install /build --prefix /out ${strip_flag:-}

# only the binary and the man page end up in the exported directory
FROM scratch AS export
COPY --from=builder /out/bin/file-probe /file-probe
COPY --from=builder /out/share/man/man1/file-probe.1.gz /file-probe.1.gz
