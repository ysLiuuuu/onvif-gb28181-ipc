# Local segmented MP4 recording

MPP-encoded Annex-B H.264 frames are sent over a non-blocking Unix
`SOCK_SEQPACKET` channel to an isolated recorder process. The recorder uses a
minimal static FFmpeg 6.1.3 build (`libavformat`, `libavcodec`, `libavutil`) to
mux MP4 without decoding or re-encoding the video.

Recording parameters and the `RecordingConfig` structure are defined in
`config/Config.h`. To enable recording, set
`recording_config.enabled = true` in `src/main.cpp`; adjust the output directory,
segment limits and queue size in the same structure or at initialization.

- Set a time or size limit to `0` to disable that limit.
- When both limits are non-zero, the first reached requests a rollover.
- Rollover waits for the next H.264 IDR, so the actual size/duration can exceed
  the configured limit by at most one GOP.
- Active files use the `.mp4.part` suffix. A graceful close writes the MP4
  trailer and atomically renames the file to `.mp4`.
- The recording process is isolated from ONVIF, RTSP and GB28181; a slow disk or
  recorder failure cannot block the camera/streaming thread. Frames are dropped
  if the IPC socket or recorder queue is full.

Build and deployment are included in the normal workflow:

```bash
./scripts/build_ffmpeg.sh  # only needed when the static FFmpeg prefix is absent
./build.sh
./deploy.sh
```
