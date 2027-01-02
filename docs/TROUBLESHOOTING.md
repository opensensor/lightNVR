# LightNVR Troubleshooting Guide

This document provides solutions for common issues you might encounter when using LightNVR.

## Table of Contents

1. [Installation Issues](#installation-issues)
2. [Startup Problems](#startup-problems)
3. [Stream Connection Issues](#stream-connection-issues)
4. [Recording Problems](#recording-problems)
5. [Web Interface Issues](#web-interface-issues)
6. [Performance Optimization](#performance-optimization)
7. [Memory Usage on Ingenic A1](#memory-usage-on-ingenic-a1)
8. [Log File Analysis](#log-file-analysis)

## Installation Issues

### Missing Dependencies

If you encounter errors about missing dependencies during installation:

```
Error: Required dependency not found: libavcodec
```

Install the required dependencies:

**Debian/Ubuntu:**
```bash
sudo apt-get update
sudo apt-get install -y \
    build-essential \
    cmake \
    pkg-config \
    libsqlite3-dev \
    libavcodec-dev \
    libavformat-dev \
    libavutil-dev \
    libswscale-dev \
    libswresample-dev \
    libavfilter-dev \
    libuv1-dev \
    libcjson-dev \
    zlib1g-dev \
    libcurl4-openssl-dev \
    libmbedtls-dev \
    libmosquitto-dev \
    libyaml-dev
```

`libmbedtls-dev` is required for authentication and ONVIF; `libmosquitto-dev`
and `libyaml-dev` are optional (without them CMake builds without MQTT or
go2rtc override validation). FFmpeg 9.x is required.

**Fedora/RHEL/CentOS:**
```bash
sudo dnf install -y \
    gcc \
    gcc-c++ \
    make \
    cmake \
    pkgconfig \
    sqlite-devel \
    ffmpeg-devel \
    libuv-devel \
    libcurl-devel \
    cjson-devel \
    zlib-devel \
    mbedtls-devel \
    mosquitto-devel \
    libyaml-devel
```

### Build Errors

If you encounter build errors:

1. Make sure all dependencies are installed
2. Clean the build directory and try again:
   ```bash
   ./scripts/build.sh --clean
   ```
3. Check the CMake output for specific error messages

## Startup Problems

### Service Won't Start

If the LightNVR service won't start:

1. Check the systemd status:
   ```bash
   sudo systemctl status lightnvr
   ```

2. Check the log file for error messages:
   ```bash
   sudo tail -f /var/log/lightnvr/lightnvr.log
   ```

3. Verify that the configuration file exists and is valid:
   ```bash
   sudo cat /etc/lightnvr/lightnvr.ini
   ```

4. Check permissions on directories:
   ```bash
   sudo ls -la /var/lib/lightnvr
   sudo ls -la /var/log/lightnvr
   ```

### PID File Issues

If you see errors related to the PID file:

1. Remove the stale PID file:
   ```bash
   sudo rm /var/run/lightnvr/lightnvr.pid
   ```

2. Ensure the directory exists and has the correct permissions:
   ```bash
   sudo mkdir -p /var/run/lightnvr
   sudo chown -R root:root /var/run/lightnvr
   ```

## Stream Connection Issues

### Can't Connect to Camera

If LightNVR can't connect to a camera:

1. Verify that the camera is online and accessible:
   ```bash
   ping camera-ip-address
   ```

2. Test the RTSP URL with another tool like VLC or ffmpeg:
   ```bash
   ffplay rtsp://username:password@camera-ip:554/stream1
   ```

3. Check for authentication issues in the log file:
   ```bash
   grep "authentication" /var/log/lightnvr/lightnvr.log
   ```

4. Verify network connectivity between the LightNVR server and the camera

### Stream Disconnects Frequently

If streams disconnect frequently:

1. Check your network stability
2. Reduce the stream resolution or frame rate in the configuration
3. Verify that the camera isn't overloaded with too many connections
4. Check if the camera has a limit on concurrent RTSP connections

### HLS Buffer Append Errors (bufferAppendError)

If you see `bufferAppendError` messages in the browser console, this typically indicates that HLS segments are not properly formatted or don't start with keyframes. The HLS writer forces keyframes at segment boundaries, keeps a six-segment playlist, and the browser player retries fragment and manifest loads.

If you still experience issues:

1. **Check camera GOP (Group of Pictures) settings**:
   - Ensure your camera's keyframe interval is set to 2 seconds or less
   - Some cameras call this "I-frame interval" or "GOP size"
   - For a 15 FPS stream, GOP should be 30 frames or less
   - For a 30 FPS stream, GOP should be 60 frames or less

2. **Verify stream codec**:
   - Ensure the camera is sending H.264 video
   - Check that the stream doesn't have B-frames (use baseline or main profile, not high profile)

3. **Check server logs** for HLS writer errors:
   ```bash
   docker logs lightnvr | grep -i "hls"
   ```

### Live Stream Video Timeouts

If you experience frequent video timeouts in the live stream:

**WebRTC live view ("Connection timeout. Check network/firewall settings." or "WebRTC connection lost. Please retry.")** — these timeouts are runtime-configurable and **do not require a rebuild** (works with the stock Docker image). Set them in `lightnvr.ini` under the `[go2rtc]` section, or via environment variables, then restart LightNVR:

```ini
[go2rtc]
; Overall time to establish the WebRTC connection before giving up (default 30000, min 1000)
webrtc_connection_timeout_ms = 45000
; Grace window after an ICE disconnect before showing "connection lost" (default 5000)
webrtc_ice_recovery_timeout_ms = 8000
```

Environment-variable equivalents (useful for Docker): `LIGHTNVR_WEBRTC_CONNECTION_TIMEOUT_MS` and `LIGHTNVR_WEBRTC_ICE_RECOVERY_TIMEOUT_MS`. They apply only while the ini file leaves the setting at its default; see [configuration overrides](DOCKER.md#configuration-overrides). The web client reads these from the authenticated `/api/client-config` bootstrap endpoint, so a plain container restart applies them.

**HLS live view** — the following buffer/timeout tuning currently still requires a source rebuild:

1. **Adjust HLS.js buffer settings** in `web/js/components/preact/HLSVideoCell.tsx`:
   ```javascript
   const sharedMemoryConfig = {
       maxBufferLength: 4,        // seconds of forward buffer
       maxMaxBufferLength: 8,     // hard ceiling
       backBufferLength: 0,       // discard played frames immediately
       enableWorker: true,
       lowLatencyMode: false,
       startLevel: 0,
       debug: false,
   };

   // go2rtc mode adds liveSyncDurationCount: 2, liveMaxLatencyDurationCount: 6.
   // Native mode adds liveSyncDurationCount: 3, liveMaxLatencyDurationCount: 10,
   // fragLoadingTimeOut: 20000, manifestLoadingTimeOut: 15000.
   ```

   The shared values above are the current low-memory defaults; increasing
   `maxBufferLength`/`maxMaxBufferLength` trades memory pressure across
   concurrent tiles for more forward buffering.

2. **Increase server-side timeouts** in `src/web/api_handlers_streaming.c`:
   - For manifest files: Increase the number of attempts and/or the wait time between attempts
   - For segment files: Increase the number of attempts and/or the wait time between attempts

3. **Network and hardware considerations**:
   - Ensure your network has sufficient bandwidth for the configured stream quality
   - If running on limited hardware (like Ingenic A1), reduce stream resolution and framerate
   - Consider enabling hardware acceleration if available

### Stale Stream Data in Live View

If a live tile keeps showing old video:

1. HLS playlists are already served with `Cache-Control: no-cache, no-store`, and the
   player starts a new go2rtc session when playback stalls, so a stale tile usually means
   the camera itself stopped sending. Check the stream's status on the **Streams** page
   and the LightNVR log for reconnect messages.
2. If something between the browser and LightNVR caches responses (a CDN, or a reverse
   proxy with caching enabled), exclude `/hls/` and `/go2rtc/` from caching; see
   [Reverse Proxy & HTTPS](REVERSE_PROXY.md).
3. Switch the tile to WebRTC or MSE, which have no playlist to go stale.
4. Reload the page to force a fresh session for every tile.

## Recording Problems

### Recordings Not Being Created

If recordings aren't being created:

1. Check if the stream is properly connected
2. Verify that recording is enabled for the stream in the **Streams** page or by
   reading `GET /api/streams/{name}` — stream settings live in the SQLite
   database, not in `lightnvr.ini`.

3. Check permissions on the recordings directory:
   ```bash
   ls -la /var/lib/lightnvr/data/recordings
   ```

4. Check available disk space:
   ```bash
   df -h
   ```

### Corrupt Recordings

If recordings are corrupt:

1. Check if the stream is stable or frequently disconnecting
2. Verify that the system has enough resources (CPU, memory)
3. Check if the storage device is reliable and not failing
4. Try reducing the recording quality or segment duration

## Web Interface Issues

> **Note:** For detailed web interface troubleshooting, including blank page issues, see [TROUBLESHOOTING_WEB_INTERFACE.md](TROUBLESHOOTING_WEB_INTERFACE.md)

### Blank Page Issue

If you see a blank page with the title "WebRTC View - LightNVR" but no content:

**For Docker:**
```bash
# Check volume mounts and recreate container
docker compose down
docker compose up -d
```

**For Native Installation:**
```bash
# Install/reinstall web assets (requires source directory)
sudo bash scripts/install_web_assets.sh

# Restart service
sudo systemctl restart lightnvr
```

**Cause:** Web assets (HTML, CSS, JavaScript files) were not installed to `/var/lib/lightnvr/www/` or were overwritten by incorrect Docker volume mounts

See [TROUBLESHOOTING_WEB_INTERFACE.md](TROUBLESHOOTING_WEB_INTERFACE.md) for detailed instructions.

### Can't Access Web Interface

If you can't access the web interface:

1. Verify that the LightNVR service is running:
   ```bash
   sudo systemctl status lightnvr
   ```

2. Check if the web server is listening on the configured port:
   ```bash
   sudo netstat -tuln | grep 8080
   ```

3. Check firewall settings:
   ```bash
   sudo iptables -L
   ```

4. Verify that the web root directory exists and has the correct permissions:
   ```bash
   ls -la /var/lib/lightnvr/www
   ```

### Authentication Issues

If you're having trouble with authentication:

Users are stored in the database, not the config file. Editing `password` in
`lightnvr.ini` has no effect on an account that already exists — that setting is read only
when the admin account is first created.

1. Stop the service:
   ```bash
   sudo systemctl stop lightnvr
   ```

2. Delete the admin account row:
   ```bash
   sqlite3 /var/lib/lightnvr/data/database/lightnvr.db \
     "DELETE FROM users WHERE username = 'admin';"
   ```

3. Restart. The account is recreated by the same rules as a first run — with the
   `[web] password` from `lightnvr.ini` if one is set (the old default `admin` is ignored);
   otherwise LightNVR prints a one-time setup token to the log:
   ```bash
   sudo systemctl start lightnvr
   ```

4. Log back in. If no `[web] password` was set, use the token from the log to choose the
   administrator password (see [SETUP.md](SETUP.md)). If other accounts exist, follow
   **Recover access with the setup token** on the login page; otherwise the setup wizard
   opens by itself. Recovery is not offered while another active administrator exists:
   ask them to reset the password from the **Users** page. If `[web] password` was supplied before the account was recreated, that
   operator-selected credential is the sign-in password.

## Performance Optimization

### High CPU Usage

If LightNVR is using too much CPU:

1. Reduce the number of streams
2. Lower the resolution and frame rate of streams
3. Use hardware acceleration if available:
   ```ini
   [hardware]
   hw_accel_enabled = true
   hw_accel_device =
   ```
4. Reduce the buffer size:
   ```ini
   [memory]
   buffer_size = 512  ; Buffer size in KB
   ```

### High Memory Usage

If LightNVR is using too much memory:

1. Reduce the number of streams
2. Lower the resolution and frame rate of streams
3. Reduce the buffer size
4. Enable and configure swap:
   ```ini
   [memory]
   use_swap = true
   swap_file = /var/lib/lightnvr/data/swap
   swap_size = 134217728  ; 128MB in bytes
   ```

## Memory Usage on Ingenic A1

The Ingenic A1 SoC has only 256MB of RAM, so memory optimization is crucial:

1. Limit the number of streams (4-8 maximum)
2. Use lower resolutions (720p or less)
3. Use lower frame rates (5-10 FPS)
4. Set appropriate buffer sizes (512KB or less)
5. Enable swap for additional virtual memory
6. Set stream priorities to ensure important streams get resources

Example configuration for Ingenic A1:

```ini
[memory]
buffer_size = 512        ; 512KB buffer size
use_swap = true
swap_file = /var/lib/lightnvr/data/swap
swap_size = 134217728    ; 128MB in bytes

[streams]
max_streams = 8
```

Create camera streams through the **Streams** page or API after startup and set
their resolution, frame rate, recording mode, and priority there. Stream
sections such as `[stream.0]` in the INI file are ignored.

## Log File Analysis

The log file is your best resource for troubleshooting. Here's how to analyze it:

1. View the entire log file:
   ```bash
   cat /var/log/lightnvr/lightnvr.log
   ```

2. View only error messages:
   ```bash
   grep "ERROR" /var/log/lightnvr/lightnvr.log
   ```

3. View only warning messages:
   ```bash
   grep "WARN" /var/log/lightnvr/lightnvr.log
   ```

4. Follow the log file in real-time:
   ```bash
   tail -f /var/log/lightnvr/lightnvr.log
   ```

5. Check for specific issues:
   ```bash
   grep "stream" /var/log/lightnvr/lightnvr.log
   grep "recording" /var/log/lightnvr/lightnvr.log
   grep "database" /var/log/lightnvr/lightnvr.log
   ```

### Common Log Messages

Here are some common log messages and what they mean:

- `Failed to connect to stream`: The RTSP connection to the camera failed
- `Stream disconnected`: The stream connection was lost
- `Failed to create recording directory`: Permission issue or disk full
- `Database error`: Problem with the SQLite database
- `Out of memory`: The system is running out of RAM
- `Swap file created`: Swap file was successfully created
- `Web server started on port 8080`: Web server is running correctly
- `Authentication failed`: Someone tried to access the web interface with incorrect credentials

## Getting Help

If you're still having issues after trying these troubleshooting steps:

1. Check the GitHub repository for known issues
2. Search the issue tracker for similar problems
3. Create a new issue with:
   - A clear description of the problem
   - Steps to reproduce
   - Relevant log file excerpts
   - Your system information (OS, hardware, etc.)
   - Your configuration file (with passwords removed)
