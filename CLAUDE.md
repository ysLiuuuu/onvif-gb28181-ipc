# Development Notes

This repository contains an ONVIF camera server for Orange Pi 5 Plus / RK3588.
The public project documentation is in [README.md](README.md); this file keeps
local agent-oriented notes separate from the user-facing documentation.

## Build

```bash
cp config/app_config.example.json config/app_config.json
./build.sh
```

The normal build is an ARM64 cross-build using the toolchain configured in
`cmake/arm64-toolchain.cmake`.

## Architecture

- `src/onvif/`: gSOAP ONVIF and WS-Discovery service.
- `src/camera/`: V4L2, RGA and Rockchip MPP capture/encoding.
- `src/streaming/`: ZLMediaKit RTSP and GB28181 media output.
- `src/recording/`: isolated MP4 recorder library, proxy and worker.
- `src/config/`: JSON configuration loading and validation.
- `third_party/camera_source/`, `third_party/spdlog/` and `gsoap/`: source
  dependencies kept with the project.

Generated build directories and downloaded cross-build dependencies are not
committed; the build scripts recreate them when needed.
