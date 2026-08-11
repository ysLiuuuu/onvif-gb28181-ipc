#!/usr/bin/env bash
set -euo pipefail
ROOT="$(dirname "$(dirname "$(readlink -f "$0")")")"
SRC="$ROOT/third_party/ffmpeg-src"
PREFIX="$ROOT/third_party/ffmpeg-arm64"
OVERLAY="$ROOT/third_party/ffmpeg-link-overlay"
SYSROOT="/home/lys/orangepi5plus-rootfs-sysroot/sysroot"
TOOLCHAIN="/home/lys/orangepi-build/toolchains/gcc-arm-11.2-2022.02-x86_64-aarch64-none-linux-gnu"
REV="01d3f764f79b2f571174a4cec855e651258f20ec"

if [[ ! -d "$SRC/.git" ]]; then
  git clone https://github.com/FFmpeg/FFmpeg.git "$SRC"
fi
git -C "$SRC" fetch --depth 1 origin "$REV"
git -C "$SRC" checkout --detach "$REV"
mkdir -p "$PREFIX" "$OVERLAY"
# The copied OPI sysroot contains an absolute libm.so symlink. This build-only
# overlay makes it resolvable without modifying the skill-provided sysroot.
ln -sf "$SYSROOT/usr/lib/aarch64-linux-gnu/libm.so.6" "$OVERLAY/libm.so"
cd "$SRC"
make distclean >/dev/null 2>&1 || true
./configure \
  --prefix="$PREFIX" --arch=aarch64 --target-os=linux --enable-cross-compile \
  --cross-prefix="$TOOLCHAIN/bin/aarch64-none-linux-gnu-" --sysroot="$SYSROOT" \
  --extra-cflags="-isystem $SYSROOT/usr/include/aarch64-linux-gnu -O2" \
  --extra-ldflags="-L$OVERLAY -B$SYSROOT/usr/lib/aarch64-linux-gnu -L$SYSROOT/usr/lib/aarch64-linux-gnu -Wl,-rpath-link,$SYSROOT/usr/lib/aarch64-linux-gnu" \
  --disable-shared --enable-static --enable-pic --disable-programs --disable-doc \
  --disable-debug --disable-network --disable-autodetect --disable-everything \
  --disable-avdevice --disable-avfilter --disable-swscale --disable-swresample \
  --enable-avformat --enable-avcodec --enable-avutil --enable-muxer=mp4 \
  --enable-protocol=file --enable-parser=h264 --enable-bsf=extract_extradata
make -j"$(nproc)"
make install
