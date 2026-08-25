# ONVIF + GB28181 IPC Server

基于 Rockchip Linux 的 ONVIF + GB28181 双协议网络摄像机服务端，面向
Orange Pi 5 Plus (RK3588 / aarch64) 开发。项目将 ONVIF 设备管理、GB28181
国标接入、Rockchip 硬件编码、RTSP 和分段录像组合在一个可部署的 IPC 服务中。

当前版本：**0.1.0**（见 [`VERSION`](VERSION) 和
[`CHANGELOG.md`](CHANGELOG.md)）。

## 功能

- ONVIF Device/Media 服务和 WS-Discovery 设备发现
- V4L2 摄像头采集
- RGA DMA-BUF BGR24 → NV12 格式转换
- Rockchip MPP H.264 硬件编码
- 基于 ZLMediaKit C++ API 的 RTSP 推流
- GB28181 SIP REGISTER、Keepalive、Catalog、INVITE/BYE 和 PS/RTP 推流
- 独立录像进程进行分段 MP4 封装，不阻塞摄像头和网络推流
- 固定默认参数、ARM64 交叉编译和板端部署脚本

## 系统结构

```text
main process
├── ONVIF child process
│   ├── HTTP Device/Media service     :8080
│   └── WS-Discovery                  UDP 3702
└── streaming process
    ├── V4L2 → RGA → MPP H.264
    ├── ZLMediaKit RTSP               :8554
    ├── GB28181 SIP client
    └── MP4 recorder worker process
```

编码后的 Annex-B H.264 帧同时进入 ZLMediaKit 和录像通道。GB28181 平台
通过 SIP INVITE 控制媒体会话，ZLMediaKit 负责将视频封装为 PS/RTP 发出。

## 目录

| 路径 | 内容 |
| --- | --- |
| `src/onvif` | gSOAP ONVIF Device/Media/Discovery 实现 |
| `src/media` | V4L2 摄像头采集、RGA 转换和 MPP H.264 编码 |
| `src/streaming` | ZLMediaKit RTSP 与 GB28181 媒体输出 |
| `src/gb28181/xml` | GB28181 MANSCDP XML 解析和组装 |
| `src/recording` | MP4 录像库、主进程代理和 worker |
| `third_party/tinyxml2` | GB28181 MANSCDP XML 解析和构造库 |
| `docs` | 运行参数、GB28181 和录像说明 |
| `scripts` | SIP、FFmpeg、ZLMediaKit 依赖构建脚本 |
| `third_party/spdlog` | 日志库头文件 |
| `gsoap` | gSOAP 引擎、ONVIF schema 和生成代码 |

下载的 ZLMediaKit、FFmpeg、eXosip2/libosip2 及其 ARM64 产物不提交到
仓库；TinyXML-2 作为源码依赖随工程编译。

## 硬件和工具链

| 设备 | 角色 |
| --- | --- |
| Orange Pi 5 Plus / RK3588 | 摄像头采集、硬件编码、ONVIF/RTSP/GB28181 服务 |
| PC x86_64 Ubuntu | ARM64 交叉编译和部署 |

默认工具链和 sysroot 路径见
[`cmake/arm64-toolchain.cmake`](cmake/arm64-toolchain.cmake)。本项目的默认
开发环境使用 `orangepi-build` 提供的 aarch64 工具链，以及从目标板同步的
sysroot。

## 构建

然后执行一键 ARM64 构建：

```bash
./build.sh              # 增量构建
./build.sh --clean      # 删除 build-arm64 后全量构建
```

首次构建时脚本可能会编译 eXosip2/libosip2 和最小化 FFmpeg。ZLMediaKit
需要单独构建：

```bash
./scripts/build_zlm.sh
./build.sh
```

构建产物位于 `build-arm64/`，包括：

- `onvif_server`
- `libmp4_recorder.so`
- `mp4_recorder_worker`

## 部署和运行

目标板默认是 `orangepi@192.168.137.2`，需要预先配置 SSH 免密登录：

```bash
./deploy.sh
```

自定义目标主机和远端目录：

```bash
./deploy.sh orangepi@192.168.137.2 /home/orangepi
```

板端运行：

```bash
cd ~
LD_LIBRARY_PATH="$PWD" ./onvif_server
```

默认服务地址：

```text
ONVIF:      http://<device-ip>:8080/onvif/device_service
Discovery:  UDP 3702 / 239.255.255.250
RTSP:       rtsp://<device-ip>:8554/live/main
```

## 运行参数

工程不再读取外部 JSON 配置。设备 IP、ONVIF、摄像头、编码、RTSP、GB28181
和录像参数，以及 `StreamingConfig`、`RecordingConfig`、`GB28181Config`
结构体，统一定义在 [`config/Config.h`](config/Config.h) 中。

GB28181 默认已启用，需要在 [`config/Config.h`](config/Config.h) 中填写并核对平台参数。

详细说明见 [`docs/GB28181.md`](docs/GB28181.md) 与
[`docs/RECORDING.md`](docs/RECORDING.md)。

真实摄像头、Rockchip MPP/RGA 和目标板环境是运行时前提，PC 上不能直接
替代板端硬件完成完整视频链路测试。

## 版本管理

版本号集中维护在根目录 `VERSION`。每次发布版本时同步更新
`CHANGELOG.md`，并创建对应 Git tag，例如：

```bash
git tag v0.1.0
git push origin v0.1.0
```

## License

项目许可证尚未确定。公开发布后，请根据项目归属补充合适的许可证文件。
