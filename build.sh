#!/usr/bin/env bash
# =============================================================
# build.sh —— 交叉编译 onvif_server (aarch64, Orange Pi 5 Plus)
#
# 用法:
#   ./build.sh        # 增量编译
#   ./build.sh -c     # 全量重建（先删 build-arm64）
# =============================================================
set -euo pipefail

BUILD_DIR=build-arm64

while [[ $# -gt 0 ]]; do
  case "$1" in
    -c|--clean) rm -rf "$BUILD_DIR"; shift ;;
    -h|--help)  sed -n '2,8p' "$0"; exit 0 ;;
    *) echo "未知参数: $1" >&2; exit 2 ;;
  esac
done

cd "$(dirname "$(readlink -f "$0")")"

if [[ ! -f third_party/sip-arm64/lib/libeXosip2.a ]]; then
  echo "==> [0/2] 交叉编译 eXosip2 + libosip2"
  ./scripts/build_sip.sh
fi

if [[ ! -f third_party/ffmpeg-arm64/lib/libavformat.a ]]; then
  echo "==> [0/2] 交叉编译最小化静态 FFmpeg"
  ./scripts/build_ffmpeg.sh
fi

# 首次配置时传入工具链，之后 cmake 自动沿用缓存
if [[ ! -e "$BUILD_DIR/CMakeCache.txt" ]]; then
  CMAKE_ARGS=(-DCMAKE_TOOLCHAIN_FILE=cmake/arm64-toolchain.cmake)
else
  CMAKE_ARGS=()
fi

echo "==> [1/2] cmake 配置"
cmake -S . -B "$BUILD_DIR" "${CMAKE_ARGS[@]}"

echo "==> [2/2] make 编译 (-j$(nproc))"
cmake --build "$BUILD_DIR" -j"$(nproc)"

BIN="$BUILD_DIR/onvif_server"
[[ -f "$BIN" ]] || { echo "错误: 未生成 $BIN" >&2; exit 1; }

echo "----------------------------------------"
echo "==> 产物: $BIN"
echo "    架构: $(file -b "$BIN" | cut -d, -f1-2)"
echo "    大小: $(ls -lh "$BIN" | awk '{print $5}')"
echo "==> 部署: ./deploy.sh"
