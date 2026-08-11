#!/usr/bin/env bash
# =============================================================
# deploy.sh —— 把交叉编译出的 onvif_server 部署到 Orange Pi 5 Plus
#
# 用法:
#   ./deploy.sh                    # 用默认值:推到 orangepi@192.168.137.2:~/
#   ./deploy.sh user@host          # 自定义目标主机
#   ./deploy.sh user@host /opt/x   # 自定义主机 + 远端目录
#
# 环境变量覆盖(优先级高于默认值,低于命令行参数):
#   ONVIF_HOST        默认 orangepi@192.168.137.2
#   ONVIF_REMOTE_DIR  默认 ~ (板子 home 目录)
#   ONVIF_LOCAL_BIN   默认 build-arm64/onvif_server
#
# 前提:本机已配好到目标主机的 SSH 免密登录(见 target-board 记忆)。
# =============================================================
set -euo pipefail

HOST="${1:-${ONVIF_HOST:-orangepi@192.168.137.2}}"
REMOTE_DIR="${2:-${ONVIF_REMOTE_DIR:-~}}"
LOCAL_BIN="${ONVIF_LOCAL_BIN:-build-arm64/onvif_server}"
ZLM_RUNTIME_LIB="third_party/ZLMediaKit-build/3rdpart/ZLToolKit/lib/libZLToolKit.so"
RECORDER_RUNTIME_LIB="build-arm64/libmp4_recorder.so"
RECORDER_WORKER="build-arm64/mp4_recorder_worker"
OPI_SYSROOT_LIB="/home/lys/orangepi5plus-rootfs-sysroot/sysroot/usr/lib/aarch64-linux-gnu"

# 切到脚本所在目录(项目根),保证相对路径有效
cd "$(dirname "$(readlink -f "$0")")"

echo "==> 本地产物 : $LOCAL_BIN"

# 1) 检查产物存在
if [[ ! -f "$LOCAL_BIN" ]]; then
  echo "错误:找不到 $LOCAL_BIN —— 先交叉编译:" >&2
  echo "    ./build.sh" >&2
  exit 1
fi

if [[ ! -f "$ZLM_RUNTIME_LIB" ]]; then
  echo "错误:找不到 ZLMediaKit 运行库 $ZLM_RUNTIME_LIB —— 先运行 ./scripts/build_zlm.sh" >&2
  exit 1
fi

# 2) 检查架构必须是 aarch64,防止误把 x86_64 原生产物推上去跑不了
arch_desc="$(file -b "$LOCAL_BIN")"
if [[ "$arch_desc" != *aarch64* ]]; then
  echo "错误:$LOCAL_BIN 不是 aarch64 架构(实际: $arch_desc)" >&2
  echo "      请用 aarch64-opi5.cmake 交叉编译后再部署。" >&2
  exit 1
fi

REMOTE_FILE="$REMOTE_DIR/onvif_server"
echo "==> 目标主机 : $HOST"
echo "==> 远端路径 : $REMOTE_FILE"
echo "==> 架构     : $arch_desc"

# 3) 停掉板子上正在运行的旧进程(覆盖运行中的二进制会报 "Text file busy")
echo "==> 停止远端 onvif_server(如未运行则忽略)..."
ssh "$HOST" "pkill -9 onvif_server 2>/dev/null || true"

# 4) 推送(远端 shell 会把 ~ 展开成 home)
echo "==> scp 推送中..."
scp "$LOCAL_BIN" "$HOST:$REMOTE_FILE"
scp "config/app_config.json" "$HOST:$REMOTE_DIR/app_config.json"
scp "$ZLM_RUNTIME_LIB" "$HOST:$REMOTE_DIR/libZLToolKit.so"
scp "$RECORDER_RUNTIME_LIB" "$HOST:$REMOTE_DIR/libmp4_recorder.so"
scp "$RECORDER_WORKER" "$HOST:$REMOTE_DIR/mp4_recorder_worker"
scp "$OPI_SYSROOT_LIB/librockchip_mpp.so.0" "$HOST:$REMOTE_DIR/librockchip_mpp.so.1"
scp "$OPI_SYSROOT_LIB/librga.so.2.1.0" "$HOST:$REMOTE_DIR/librga.so.2"

# 4) 远端赋予可执行权限并核对
echo "==> 远端 chmod +x 并核对..."
ssh "$HOST" "chmod +x $REMOTE_FILE $REMOTE_DIR/mp4_recorder_worker && ls -lh $REMOTE_FILE $REMOTE_DIR/libZLToolKit.so $REMOTE_DIR/mp4_recorder_worker"

echo "==> 完成 ✅"
echo "    板子上运行: ssh $HOST 'cd $REMOTE_DIR && LD_LIBRARY_PATH=$REMOTE_DIR $REMOTE_FILE app_config.json'"
