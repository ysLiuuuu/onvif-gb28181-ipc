#!/usr/bin/env bash
# =============================================================
# scripts/build_zlm.sh
# 交叉编译 ZLMediaKit (aarch64, Orange Pi 5 Plus) —— 源码级集成版
#
# 用法:
#   ./scripts/build_zlm.sh              # 克隆 + 编译
#   ./scripts/build_zlm.sh --skip-clone # 已有源码，只重新编译
#
# 产出（供 onvif_server 源码级 C++ 集成使用）:
#   源码树 third_party/ZLMediaKit-src/      ← C++ 头文件 (src/, 3rd_party/ZLToolKit/src)
#   库    third_party/ZLMediaKit-src/release/ ← CMake 静态库
#
# 注意：层次②集成用的是 ZLM 的 C++ 类（MultiMediaSourceMuxer 等），
#       这些头文件位于源码树 src/ 下，不在标准 install 输出里，
#       所以必须保留源码树，由 CMakeLists.txt 指向它。
# =============================================================
set -euo pipefail

SCRIPT_DIR="$(dirname "$(readlink -f "$0")")"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
TOOLCHAIN="$PROJECT_ROOT/cmake/arm64-toolchain.cmake"
ZLM_SRC="$PROJECT_ROOT/third_party/ZLMediaKit-src"
ZLM_BUILD="$PROJECT_ROOT/third_party/ZLMediaKit-build"

SKIP_CLONE=0
for arg in "$@"; do
  [[ "$arg" == "--skip-clone" ]] && SKIP_CLONE=1
done

cd "$PROJECT_ROOT"

# ── 1. 获取源码（含 ZLToolKit 子模块）──────────────────────────
if [[ $SKIP_CLONE -eq 0 ]]; then
  echo "==> [1/4] 克隆 ZLMediaKit 源码..."
  rm -rf "$ZLM_SRC"
  git clone --depth=1 \
    https://github.com/ZLMediaKit/ZLMediaKit.git \
    "$ZLM_SRC"
  cd "$ZLM_SRC"
  # ZLToolKit 是 ZLM 的核心依赖（EventPoller/Socket/Util 等）
  git submodule update --init --recursive
  cd "$PROJECT_ROOT"
else
  echo "==> [1/4] 跳过克隆（使用已有源码）"
fi

# ── 2. cmake 配置 ─────────────────────────────────────────────
echo "==> [2/4] cmake 配置 (aarch64 交叉编译)..."
rm -rf "$ZLM_BUILD"
cmake -S "$ZLM_SRC" -B "$ZLM_BUILD" \
  -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN"        \
  -DCMAKE_BUILD_TYPE=Release                 \
  -DENABLE_WEBRTC=OFF                        \
  -DENABLE_SRT=OFF                           \
  -DENABLE_FFMPEG=OFF                        \
  -DENABLE_MP4=ON                            \
  -DENABLE_OPENSSL=ON                        \
  -DENABLE_RTPPROXY=ON                       \
  -DENABLE_API=ON                            \
  -DBUILD_SHARED_LIBS=ON

# ── 3. 编译（只编 ZLMediaKit 库，不编 MediaServer 可执行文件）──
echo "==> [3/4] 编译 (-j$(nproc))..."
cmake --build "$ZLM_BUILD" -j"$(nproc)" --target ext-codec

# ── 4. 检查源码树中的静态库产物 ─────────────────────────────
echo "==> [4/4] 检查 ZLMediaKit 静态库产物..."
test -f "$ZLM_SRC/release/linux/Release/libzlmediakit.a"

echo ""
echo "========================================"
echo "ZLMediaKit 交叉编译完成"
echo "  C++ 头文件 : $ZLM_SRC/src/"
echo "              $ZLM_SRC/3rd_party/ZLToolKit/src/"
echo "  静态库     : $ZLM_SRC/release/linux/Release/"
echo ""
echo "下一步: ./build.sh 编译 onvif_server"
echo "========================================"
