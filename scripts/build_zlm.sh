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
#   库    third_party/zlmediakit/lib/libZLMediaKit.so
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
ZLM_INSTALL="$PROJECT_ROOT/third_party/zlmediakit"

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
  -DCMAKE_INSTALL_PREFIX="$ZLM_INSTALL"      \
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

# ── 4. 收集产物 ───────────────────────────────────────────────
echo "==> [4/4] 收集库文件到 $ZLM_INSTALL/lib/..."
mkdir -p "$ZLM_INSTALL/lib"

# 拷贝 libZLMediaKit.so（链接名 + 真实版本号文件）
cp -a "$ZLM_BUILD"/release/Linux/Debug/libZLMediaKit.so* \
      "$ZLM_INSTALL/lib/" 2>/dev/null || \
cp -a "$ZLM_BUILD"/release/Linux/Release/libZLMediaKit.so* \
      "$ZLM_INSTALL/lib/" 2>/dev/null || \
find "$ZLM_BUILD" -name "libZLMediaKit.so*" -exec cp -a {} "$ZLM_INSTALL/lib/" \;

# ZLToolKit 库（ZLM 静态依赖，通常已并入 libZLMediaKit；保险起见也拷一份）
find "$ZLM_BUILD" -name "libZLToolKit.so*" -exec cp -a {} "$ZLM_INSTALL/lib/" \; 2>/dev/null || true

# 新版 ZLMediaKit 的 C++ 核心固定生成静态库（target: zlmediakit）。
find "$ZLM_SRC/release" -name "libzlmediakit.a" -exec cp -a {} "$ZLM_INSTALL/lib/" \;
find "$ZLM_SRC/release" \( -name "libext-codec.a" -o -name "libmpeg.a" \
  -o -name "libjsoncpp.a" -o -name "libflv.a" -o -name "libmov.a" \) \
  -exec cp -a {} "$ZLM_INSTALL/lib/" \;

echo ""
echo "========================================"
echo "ZLMediaKit 交叉编译完成"
echo "  C++ 头文件 : $ZLM_SRC/src/"
echo "              $ZLM_SRC/3rd_party/ZLToolKit/src/"
echo "  动态库     : $ZLM_INSTALL/lib/"
echo ""
echo "下一步: ./build.sh 编译 onvif_server"
echo "========================================"
