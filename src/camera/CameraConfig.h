/* src/camera/CameraConfig.h
 * Centralized camera and encoder configuration.
 * Edit this file to change resolution, framerate, bitrate, or device path.
 */
#pragma once

/* ── Video source ─────────────────────────────────────── */
#define CAM_DEVICE_PATH  "/dev/video0"
#define CAM_BUFFER_COUNT 3

/* ── Resolution & framerate ──────────────────────────── */
#define CAM_WIDTH   640
#define CAM_HEIGHT  480
#define CAM_FPS     30        /* /dev/video0 YUYV 640x480 native mode */

/* ── H.264 encoder bitrate (bps) ─────────────────────── */
#define CAM_BPS_TARGET  4000000   /* 4 Mbps */
#define CAM_BPS_MAX     6000000   /* 6 Mbps */
#define CAM_BPS_MIN     1000000   /* 1 Mbps */
#define CAM_GOP         60        /* keyframe every 2 s at 30 fps */

/* ── RTSP server ─────────────────────────────────────── */
#define RTSP_PORT       8554
#define RTSP_STREAM_NAME "live"   /* rtsp://<ip>:8554/live */
