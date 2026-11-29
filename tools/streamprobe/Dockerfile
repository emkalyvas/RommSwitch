# Build environment for streamprobe: the PC-side check of RommSwitch's stream mode.
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
      g++ make pkg-config ca-certificates \
      libcurl4-openssl-dev libavcodec-dev libavutil-dev libswscale-dev libopus-dev libzstd-dev \
    && rm -rf /var/lib/apt/lists/*
