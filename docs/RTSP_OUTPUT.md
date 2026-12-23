# RTSP audio output

XMMS can publish its selected playback as an audio-only RTSP stream through the
optional **RTSP Audio Stream Output (FFmpeg)** output plugin. It uses the
configured host, port, and relative stream path; it does not change or inspect
other outputs, camera routes, or microphone/desktop capture.

## Build and configure

The plugin is opt-in because it needs the `ffmpeg` executable at runtime. Build
with `-DXMMS_ENABLE_RTSP=ON`; CMake checks that FFmpeg supports AAC encoding and
RTSP output. Set `-DXMMS_ENABLE_RTSP=OFF` to omit it (the default).
At runtime FFmpeg must include AAC encoding and RTSP publishing support.

In XMMS, open **Preferences → Audio I/O Plugins**, select **RTSP Audio Stream
Output (FFmpeg)**, and open its configuration. Set the hostname, RTSP port,
stream path, and maximum audio buffer. The default target is
`rtsp://127.0.0.1:8554/xmms-audio`. Configuration is stored in XMMS's normal
`~/.xmms/config` file under `[RTSP]`:

```ini
[RTSP]
host=jmh
port=8554
path=xmms-audio
buffer_ms=1500
```

The target must be an RTSP server that accepts publishing at that path. For
MediaMTX, create or allow a dedicated publish path and have subscribers read
`rtsp://jmh:8554/xmms-audio`. Keep the listener on a trusted/private network and
use the server's access controls. This plugin version deliberately does not
accept a username or password: FFmpeg command-line arguments can be visible to
local process inspectors, so credentials are not placed in the RTSP URL.

## Runtime behavior

XMMS supplies decoded PCM to the output plugin. A bounded queue forwards it to
an FFmpeg child process, which encodes AAC and publishes over RTSP/TCP. The
queue is limited by the configured buffer duration; a stalled/failed publisher
stops instead of blocking the XMMS audio callback. Stop, output switch, and
shutdown close the input pipe and reap the child. Seek/flush discards queued
audio and resets XMMS's output-time accounting.

This is a selectable output sink, following the existing XMMS output-plugin
contract. It replaces the selected ALSA/PulseAudio sink while active; a
speaker-plus-network tee would require a separate output design.
