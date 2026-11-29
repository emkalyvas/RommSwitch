#!/usr/bin/env bash
# Builds the FFmpeg that RommSwitch links: devkitPro's switch-ffmpeg 7.1 (with its NVDEC
# "nvtegra" hardware decoding patches) plus RommSwitch's fixes in patches/, configured with
# only what the stream player needs (H.264/H.265 decoding, avcodec + avutil).
#
# Runs inside the devkitpro/devkita64 image (build.sh does that) and installs to deps/ffmpeg.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
PREFIX=$ROOT/deps/ffmpeg
WORK=$ROOT/deps/ffmpeg-build
STAMP=$PREFIX/.built-$(cat patches/*.patch scripts/build-ffmpeg.sh | sha256sum | cut -c1-16)

if [[ -f "$STAMP" ]]; then
  exit 0
fi

FFMPEG_VERSION=7.1
FFMPEG_SHA256=40973d44970dbc83ef302b0609f2e74982be2d85916dd2ee7472d30678a7abe6
# devkitPro/pacman-packages, switch/ffmpeg at a pinned commit.
DKP_COMMIT=5c46517a8a1a1f0939a90b8068655ea00fa125b9
DKP_URL=https://raw.githubusercontent.com/devkitPro/pacman-packages/$DKP_COMMIT/switch/ffmpeg
DKP_PATCH_SHA256=1792380b992e3554a4abcddf0d7b395bfd8c118ac7c6e38c8f2fb0d39753a390
DKP_TLS_SHA256=57ea7ec8ed26d13d3172d0fd589b7883d22f0c180d50b7434fcc73fb2b3ab7d7

echo "**** building FFmpeg $FFMPEG_VERSION for RommSwitch (first build only, a few minutes) ****"
rm -rf "$WORK" "$PREFIX"
mkdir -p "$WORK" "$PREFIX"
cd "$WORK"
fetch() { curl -fsSL -o "$2" "$1" && echo "$3  $2" | sha256sum -c --quiet; }
fetch "https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VERSION.tar.xz" ffmpeg.tar.xz "$FFMPEG_SHA256"
fetch "$DKP_URL/ffmpeg-$FFMPEG_VERSION.patch" dkp.patch "$DKP_PATCH_SHA256"
fetch "$DKP_URL/tls.patch" dkp-tls.patch "$DKP_TLS_SHA256"
tar xf ffmpeg.tar.xz
cd "ffmpeg-$FFMPEG_VERSION"
patch -s -Np1 -i ../dkp.patch
patch -s -Np1 -i ../dkp-tls.patch
for p in "$ROOT"/patches/ffmpeg-*.patch; do
  echo "applying $(basename "$p")"
  patch -s -Np1 -i "$p"
done

source /opt/devkitpro/switchvars.sh
# --enable-gpl: devkitPro's nvtegra (NVDEC) code is GPL-only, and without it there is no
# hardware decoding. This makes the linked FFmpeg, and so the .nro, GPL (the sources stay MIT).
./configure --prefix="$PREFIX" --enable-gpl --disable-shared --enable-static \
  --cross-prefix=aarch64-none-elf- --enable-cross-compile \
  --arch=aarch64 --cpu=cortex-a57 --target-os=horizon --enable-pic \
  --extra-cflags='-D__SWITCH__ -D_GNU_SOURCE -O2 -march=armv8-a -mtune=cortex-a57 -mtp=soft -fPIC -ftls-model=local-exec' \
  --extra-ldflags="-fPIE -L${PORTLIBS_PREFIX}/lib -L${DEVKITPRO}/libnx/lib" \
  --disable-runtime-cpudetect --disable-programs --disable-debug --disable-doc --disable-autodetect \
  --enable-asm --enable-neon \
  --disable-everything --disable-avdevice --disable-avformat --disable-avfilter \
  --disable-swscale --disable-swresample --disable-network \
  --enable-decoder=h264,hevc --enable-hwaccel=h264_nvtegra,hevc_nvtegra \
  --enable-libnx --enable-nvtegra >/dev/null
grep -q "#define CONFIG_NVTEGRA 1" config.h || { echo "FFmpeg configure dropped nvtegra" >&2; exit 1; }
grep -q "#define CONFIG_H264_NVTEGRA_HWACCEL 1" config_components.h || { echo "FFmpeg configure dropped h264_nvtegra" >&2; exit 1; }
make -s -j"$(nproc)"
make -s install
rm -rf "$PREFIX/share"
touch "$STAMP"
echo "**** FFmpeg installed in deps/ffmpeg ****"
