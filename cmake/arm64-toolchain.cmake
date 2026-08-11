# ARM64 交叉编译工具链文件
# Orange Pi 5 Plus (RK3588) 交叉编译配置

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

# OrangePi 工具链根目录
set(TOOLCHAIN_ROOT /home/lys/orangepi-build/toolchains/gcc-arm-11.2-2022.02-x86_64-aarch64-none-linux-gnu)

# 指定交叉编译器
set(CMAKE_C_COMPILER ${TOOLCHAIN_ROOT}/bin/aarch64-none-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER ${TOOLCHAIN_ROOT}/bin/aarch64-none-linux-gnu-g++)

# 设置 sysroot（从板卡拉取的 rootfs + 提取的 MPP/RGA）
set(CMAKE_SYSROOT /home/lys/orangepi5plus-rootfs-sysroot/sysroot)
set(CMAKE_FIND_ROOT_PATH ${CMAKE_SYSROOT})

# ARM none-linux-gnu 工具链不认识 Debian multiarch 路径；
# -B   : 告诉链接器在此目录找 crt1.o 等启动文件
# -L   : 添加库搜索路径（libm.so.6、libstdc++ 等）
# -rpath-link : 链接时解析间接依赖（libstdc++ → libm 等）
set(MULTIARCH_LIB "${CMAKE_SYSROOT}/usr/lib/aarch64-linux-gnu")
set(_LDFLAGS "-B${MULTIARCH_LIB} -L${MULTIARCH_LIB} -Wl,-rpath-link,${MULTIARCH_LIB}")
set(CMAKE_EXE_LINKER_FLAGS_INIT    "${_LDFLAGS}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_LDFLAGS}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_LDFLAGS}")

# 配置查找模式（只在 sysroot 中查找库和头文件，不查找程序）
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Debian multiarch: bits/wordsize.h 等架构相关头在 aarch64-linux-gnu/ 下，
# --sysroot 不会自动搜此路径，显式添加
set(MULTIARCH_INC "${CMAKE_SYSROOT}/usr/include/aarch64-linux-gnu")
set(CMAKE_C_FLAGS_INIT   "-isystem ${MULTIARCH_INC}")
set(CMAKE_CXX_FLAGS_INIT "-isystem ${MULTIARCH_INC}")
