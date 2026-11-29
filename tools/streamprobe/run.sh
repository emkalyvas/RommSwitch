#!/usr/bin/env bash
# Runs streamprobe against a RomM server from this PC, in Docker (no local dev packages needed).
#   tools/streamprobe/run.sh --server https://games.example.net [--rom ID] [--seconds 20] [--save]
# Starts a real streaming session on the server and ends it WITHOUT saving unless --save.
# The probe's RomM token is kept in ~/.config/rommswitch-probe/token.
set -euo pipefail
cd "$(dirname "$0")/../.."
IMAGE=rommswitch-streamprobe
docker build -q -t "$IMAGE" tools/streamprobe >/dev/null
mkdir -p "$HOME/.config/rommswitch-probe" build-tests/probe-out
RUN=(docker run --rm -t --network host --security-opt label=disable -u "$(id -u):$(id -g)"
     -e HOME=/home/probe -v "$HOME/.config/rommswitch-probe:/home/probe/.config/rommswitch-probe"
     -v "$PWD":/src -w /src/tools/streamprobe "$IMAGE")
"${RUN[@]}" make -s
"${RUN[@]}" ../../build-tests/streamprobe --out /src/build-tests/probe-out "$@" || { echo "streamprobe exited with code $?"; exit 1; }
