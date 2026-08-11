# Configuration

The runtime configuration is a JSON file. Start from the public template:

```sh
cp config/app_config.example.json config/app_config.json
```

The local `config/app_config.json` is intentionally ignored by Git because it
contains device addresses and credentials.

The application requires these top-level objects:

- `device`: device IPv4 address used by ONVIF and GB28181.
- `onvif`: HTTP port and WS-UsernameToken credentials.
- `camera`: V4L2 device, resolution, frame rate and buffer count.
- `encoder`: H.264 bitrate range and GOP length.
- `streaming`: RTSP port and ZLMediaKit app/stream names.
- `gb28181`: SIP platform and media-session settings.
- `recording`: segmented MP4 output settings.

Invalid or incomplete JSON is rejected before any service starts. Changes take
effect after restart.

## Runtime

On the development board, the deployment script places the configuration next
to the executable:

```sh
LD_LIBRARY_PATH="$HOME" "$HOME/onvif_server" "$HOME/app_config.json"
```

The default service endpoints are:

```text
ONVIF HTTP:  http://<device-ip>:8080/onvif/device_service
Discovery:   UDP 3702 / 239.255.255.250
RTSP:        rtsp://<device-ip>:8554/live/main
```
