# Changelog

All notable changes to this project are documented here.

The repository is named `onvif-gb28181-ipc` to make its two device-facing
protocols explicit.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project uses [Semantic Versioning](https://semver.org/).

## [0.1.0] - 2026-08-11

### Added

- ONVIF Device and Media services with WS-Discovery support.
- Rockchip V4L2 capture, RGA color conversion and MPP H.264 encoding.
- ZLMediaKit-based RTSP streaming.
- GB28181 SIP registration, catalog handling and PS/RTP media sending.
- Isolated segmented MP4 recording worker.
- ARM64 cross-compilation and Orange Pi deployment scripts.
- JSON configuration validation and a sanitized public configuration template.
