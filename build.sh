#!/usr/bin/env bash
# Builds RommSwitch.nro in the official devkitPro Docker image (no local toolchain needed).
#   ./build.sh          build the .nro
#   ./build.sh clean    remove build output
#   ./build.sh test     run the host unit tests (needs g++)
set -euo pipefail
cd "$(dirname "$0")"

if [[ "${1:-}" == "test" ]]; then
  exec make -C tests run
fi

IMAGE="${DEVKITPRO_IMAGE:-devkitpro/devkita64:latest}"
exec docker run --rm \
  -u "$(id -u):$(id -g)" \
  --security-opt label=disable \
  -v "$PWD":/src -w /src \
  "$IMAGE" \
  bash -c "${1:+true || }scripts/build-ffmpeg.sh && make -j\$(nproc) ${1:-}"
