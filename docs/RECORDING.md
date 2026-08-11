# Local segmented MP4 recording

MPP-encoded Annex-B H.264 frames are sent over a non-blocking Unix
`SOCK_SEQPACKET` channel to an isolated recorder process. The recorder uses a
minimal static FFmpeg 6.1.3 build (`libavformat`, `libavcodec`, `libavutil`) to
mux MP4 without decoding or re-encoding the video.

Configuration is read from the `recording` object in `config/app_config.json`:

```json
{
  "enabled": true,
  "output_dir": "/home/orangepi/recordings",
  "segment_duration_seconds": 300,
  "segment_size_mb": 256,
  "max_queue_frames": 120
}
```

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
