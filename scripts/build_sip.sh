#!/usr/bin/env bash
# Cross-build static libosip2 + libeXosip2 for the Orange Pi sysroot.
set -euo pipefail

ROOT_DIR="$(dirname "$(dirname "$(readlink -f "$0")")")"
TOOLCHAIN_ROOT="/home/lys/orangepi-build/toolchains/gcc-arm-11.2-2022.02-x86_64-aarch64-none-linux-gnu"
SYSROOT="/home/lys/orangepi5plus-rootfs-sysroot/sysroot"
PREFIX="$ROOT_DIR/third_party/sip-arm64"
OSIP_SRC="$ROOT_DIR/third_party/osip-src"
EXOSIP_SRC="$ROOT_DIR/third_party/exosip-src"
OSIP_REV="e2cd483bb668f47e089ee3be9df035ff3281b4af"
EXOSIP_REV="79d4781780548535a63bb2718034a4ba7d18e8d6"
CC="$TOOLCHAIN_ROOT/bin/aarch64-none-linux-gnu-gcc"
COMMON_CFLAGS="--sysroot=$SYSROOT -isystem $SYSROOT/usr/include/aarch64-linux-gnu -O2 -fPIC"
COMMON_LDFLAGS="--sysroot=$SYSROOT -B$SYSROOT/usr/lib/aarch64-linux-gnu -L$SYSROOT/usr/lib/aarch64-linux-gnu"

fetch_source() {
  local url="$1" destination="$2" revision="$3"
  if [[ ! -d "$destination/.git" ]]; then
    git clone "$url" "$destination"
  fi
  git -C "$destination" fetch --depth 1 origin "$revision"
  git -C "$destination" checkout --detach "$revision"
}

fetch_source https://git.savannah.gnu.org/git/osip.git "$OSIP_SRC" "$OSIP_REV"
fetch_source https://git.savannah.nongnu.org/git/exosip.git "$EXOSIP_SRC" "$EXOSIP_REV"
mkdir -p "$PREFIX"

pushd "$OSIP_SRC" >/dev/null
autoreconf -fi
CC="$CC" CFLAGS="$COMMON_CFLAGS" LDFLAGS="$COMMON_LDFLAGS" \
  ./configure --host=aarch64-none-linux-gnu --prefix="$PREFIX" \
  --disable-shared --enable-static
make -j"$(nproc)"
make install
popd >/dev/null

pushd "$EXOSIP_SRC" >/dev/null
autoreconf -fi
PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig" CC="$CC" \
  CFLAGS="$COMMON_CFLAGS" CPPFLAGS="-I$PREFIX/include" \
  LDFLAGS="$COMMON_LDFLAGS -L$PREFIX/lib" \
  ./configure --host=aarch64-none-linux-gnu --prefix="$PREFIX" \
  --disable-shared --enable-static --disable-openssl
make -j"$(nproc)"
make install
popd >/dev/null

file "$PREFIX/lib/libeXosip2.a"
