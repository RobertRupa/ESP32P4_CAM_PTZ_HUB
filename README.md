# ESP32-P4 CAM PTZ HUB

ESP-IDF firmware for an ESP32-P4 camera pan/tilt hub: Wi-Fi with a setup captive portal and mDNS, a MIPI-CSI camera view for observation and photography, and manually commanded pan/tilt servos for framing, combined on one web page.

## Project files

- [PROJECT.md](PROJECT.md): existing project requirements.
- [HARDWARE.md](HARDWARE.md): existing hardware notes.
- [Board references](docks/ESP32-P4-Module-DEV-KIT): existing vendor materials.
- `main/`: application entry point.
- `components/network/`: Wi-Fi, captive portal, mDNS and the shared HTTP server.
- `components/ptz/`: manual pan/tilt servo control, the combined camera and pan/tilt page, and the pan/tilt API.
- `components/camera/`: MIPI-CSI sensor auto-detection, capture, hardware JPEG encoding, snapshot API and MJPEG stream.
- `sdkconfig.defaults`: default chip target, PSRAM and camera sensor options.
- `.vscode/`: portable editor and build-task configuration.

## Development setup

Install an ESP-IDF release supporting ESP32-P4 and its toolchain. The SDK version and installation path are not pinned by this bootstrap. A user-reported ESP-IDF 6.1 build and verified ESP-IDF 5.5.5 startup-only hardware validation are documented below. Later network and camera validation and manual pan/tilt API validation are documented below; physical servo movement remains unverified.

In VS Code, open the repository root or `ESP32P4_CAM_PTZ_HUB.code-workspace`. Install the recommended Espressif ESP-IDF and Microsoft C/C++ extensions. Configure a local SDK using the ESP-IDF extension, select ESP32-P4 as the device target and select the serial port. The native ESP-IDF sidebar provides build, flash and monitor commands. Custom VS Code tasks require `idf.py` in the environment inherited by VS Code; launch VS Code from an activated ESP-IDF shell if necessary.

From an activated ESP-IDF shell, in the repository root:

```sh
idf.py build
idf.py size
```

For an explicitly selected development board, `idf.py` auto-detects the serial port when `-p` is omitted (the VS Code flash/monitor tasks rely on this). Make sure only the intended board is connected, and no other monitor holds the port:

```sh
idf.py flash monitor
```

The USB Serial/JTAG port can re-enumerate (for example `/dev/ttyACM0` → `/dev/ttyACM1`) after a reset; auto-detection follows it. Pass `-p <port>` only to override.

The default build task is available via Ctrl+Shift+B. IntelliSense uses the compilation database produced by the first configure/build. Use the extension to choose the board-specific debug configuration rather than assuming a JTAG interface.

## Scope and status

This revision provides networking (Wi-Fi station mode, a setup captive portal and mDNS), a MIPI-CSI camera view and manual pan/tilt servo control (see below). PSRAM is enabled for the camera frame buffers. Audio, display, touch, Ethernet, USB and all other peripheral drivers remain unimplemented; apart from the camera interface, the two servo signals are the only driven outputs. The camera is limited to standalone observation, photography and manual framing: there is no image analysis, and pan/tilt is moved only by explicit user commands (no automatic positioning or tracking, no weapon or firing integration). The physical flash capacity was detected as 16 MB during validation; the firmware retains a 2 MB flash configuration.

Do not expose unauthenticated interfaces to untrusted networks. The setup portal is an open (passwordless) access point and the HTTP endpoints, including servo control and the camera view, have no authentication: anyone on the same network (or connected to the open setup access point) can move the servos and watch the camera.

## Networking

Implemented in [components/network](components/network). Wi-Fi runs on the onboard ESP32-C6 through ESP-Hosted over SDIO (CLK 18, CMD 19, D0–D3 14–17, C6 reset GPIO54; see [SPECS.MD](docks/ESP32-P4-Module-DEV-KIT/SPECS.MD)). The host `esp_hosted` version must match the C6 firmware; the validated board ships ESP-Hosted 3.1.0, so the component requires `esp_hosted ^3.1.0`. Host 2.x fails Wi-Fi initialization against this firmware.

- **Boot:** stored credentials (host NVS namespace `net`) are tried up to `HUB_STA_MAX_RETRY` times. With none stored, or after failures, an open SoftAP `PTZ-Hub-XXXX` (last two bytes of the AP MAC) starts on channel 1, and the station keeps retrying every `HUB_STA_RETRY_INTERVAL_S` seconds.
- **Captive portal:** a DNS server answers every A query with `192.168.4.1` and unknown HTTP paths redirect to `http://192.168.4.1/`, so phones open the setup page automatically. The page (plain HTML forms, no JavaScript) scans networks, accepts an SSID/password and can forget stored credentials. The portal closes `HUB_PORTAL_GRACE_S` seconds after the station gets an IP.
- **mDNS:** the hub answers as `<HUB_HOSTNAME>.local` (default `ptz-hub.local`) and advertises `_http._tcp` on port 80 with TXT `path=/`.
- **HTTP:** `GET /` status/setup page, `GET /api/status` JSON status, `POST /wifi`, `POST /scan`, `POST /forget`.

The `system` object in `GET /api/status` reports uptime in seconds and two byte-addressable heap pools, `internal_heap` and `psram_heap`. Each includes `free_bytes`, `min_free_bytes` (sum of each matching heap region's low-water mark since boot), and `largest_free_block_bytes` (the largest contiguous allocation currently available). An unavailable pool reports zeros.

Options are under **PTZ Hub network** in `idf.py menuconfig`: `HUB_HOSTNAME`, `HUB_AP_SSID_PREFIX`, `HUB_STA_MAX_RETRY`, `HUB_STA_RETRY_INTERVAL_S`, `HUB_PORTAL_GRACE_S`.

## Pan / tilt

Implemented in [components/ptz](components/ptz). Two RC servos are driven by LEDC at 50 Hz (14-bit duty, about 1.2 µs resolution): **PAN on GPIO5 (header pin 16), TILT on GPIO4 (header pin 18)** (GPIOs from [HARDWARE.md](HARDWARE.md), axis assignment swapped on request; configurable as `PTZ_PAN_GPIO` / `PTZ_TILT_GPIO`).

**Wiring:** power the servos from a separate 5 V supply rated for their stall current, join its ground to the board ground, and connect only the signal wires to GPIO5 (pan) and GPIO4 (tilt). Do not power servos from the board's 3V3 header pins. Standard hobby servos accept the 3.3 V signal level; check your servo's datasheet.

- **Positions** are logical degrees 0–180, mapped linearly to the per-axis pulse calibration (default 500 µs at 0°, 2500 µs at 180°). Every target is clamped to the configured limits.
- **Motion** ramps toward the target at the configured speed (default 90 °/s) from a 20 ms `esp_timer` tick that only runs while moving; requests never block.
- **Start-up:** outputs are released (signal held low, no pulses) until the first command. The physical position is unknown then, so the first command snaps the servos to the last known position (home after boot) and ramps from there. **Release** stops the pulses again so the servos stop holding.
- **Configuration** (limits, home, pulse calibration, direction reversal, speed) is validated and stored in NVS namespace `ptz`; it survives reboot and can be restored to defaults. Narrowing limits ramps an out-of-range servo back into range rather than jumping.
- **Calibration:** start with conservative pulse widths, then widen them until each mechanical end is reached without stalling (buzzing), and set limits inside that range. Use **Reverse direction** if an axis moves the wrong way; "up" increases tilt.

Web page: `http://ptz-hub.local/ptz` (linked from `/` as "Camera and pan/tilt"), shared with the camera view (see [Camera](#camera)). It uses plain HTML forms that work without JavaScript; a small inline script submits them with `fetch` and updates only the position and configuration sections. Arrow keys nudge by the selected step.

API (form-encoded `POST` bodies; responses are the `GET /api/ptz` JSON, or `{"error":...}` with status 400 for invalid input; browsers sending `Accept: text/html` get a 303 back to `/ptz`):

| Endpoint | Fields |
| --- | --- |
| `GET /api/ptz` | Status (`output`, `moving`, per axis `gpio`, `current`, `target`, `pulse_us`) and configuration |
| `POST /api/ptz/move` | `pan`, `tilt` in degrees (either or both) |
| `POST /api/ptz/nudge` | `dpan`, `dtilt` in degrees, or `dir` = `left`/`right`/`up`/`down` with `step` |
| `POST /api/ptz/home`, `/stop`, `/release` | none |
| `POST /api/ptz/config` | any of `speed`, `{pan,tilt}_min`, `_max`, `_home`, `_pulse_min`, `_pulse_max`, `_invert` (absent fields unchanged) |
| `POST /api/ptz/config/reset` | none |

`GET /api/status` also includes the `ptz` status. Example: `curl -d "pan=120&tilt=60" http://ptz-hub.local/api/ptz/move`.

Kconfig defaults are under **PTZ Hub pan/tilt**: GPIOs, default pulse range, home and speed.

## Camera

Implemented in [components/camera](components/camera) with Espressif `esp_video` 2.6.0 (`esp_cam_sensor` 2.7.0, `esp_ipa` 2.5.0; pinned in `dependencies.lock`). The camera connects to the board's 2-lane MIPI-CSI connector; sensor control (SCCB) uses I2C0 on GPIO8 (SCL) and GPIO7 (SDA) at 100 kHz, as in the Waveshare BSP. Connect or change the sensor only while the board is powered off.

- **Auto-detection:** at boot every enabled sensor driver probes the SCCB bus and the first one that answers is used. Enabled drivers (MIPI-CSI, default mode): OV5647 (RAW10 1280×960 binning, 45 fps), OV5645 (YUV422 1280×960, 30 fps), SC2336 and SC202CS (RAW8 1280×720, 30 fps), SC2337P (RAW10 1088×1080, 30 fps). Probes for absent sensors log errors such as `ov5645: Camera get sensor ID failed`; these are expected. Only OV5647 has been tested. IMX219 (Raspberry Pi camera v2) and USB UVC cameras are not supported.
- **Pipeline:** RAW sensors go through the ISP (with Espressif's default IPA tuning for the sensor) to RGB565; the hardware JPEG encoder compresses frames at `PTZ_CAMERA_JPEG_QUALITY` (default 80). The sensor streams continuously so exposure stays settled; frames are only encoded while a snapshot or stream is requested, at most `PTZ_CAMERA_STREAM_MAX_FPS` (default 15) per second.
- **Failure handling:** without a detected sensor the hub runs normally, `/api/camera` reports `not_detected` and the page shows "Camera not detected". Pan/tilt does not depend on the camera.
- **Memory:** PSRAM (32 MB detected, 200 MHz) is enabled via `CONFIG_SPIRAM`; `CONFIG_IDF_EXPERIMENTAL_FEATURES` is required for the 200 MHz option on ESP-IDF 5.5.

Web view: the `/ptz` page shows the camera beside the pan/tilt controls (stacked on narrow screens). Without JavaScript it shows a still taken at page load, with **Save photo** (JPEG download) and **New still** links. With JavaScript the image switches to the MJPEG stream on port 81, falls back to one still per second if the stream is unavailable (for example, all viewer slots in use), and pauses while the tab is hidden.

| Endpoint | Description |
| --- | --- |
| `GET /api/camera` | `state` (`off`, `not_detected`, `error`, `ready`), `sensor`, `mode`, `pixel_format`, `width`, `height`, `sensor_fps`, frame counters, `stream_clients`, `stream_max_clients`, `stream_port`, `error` |
| `GET /api/camera/snapshot.jpg` | A freshly encoded JPEG; `?download=1` adds `Content-Disposition: attachment`. 503 without a camera |
| `GET http://<hub>:81/stream` | `multipart/x-mixed-replace` MJPEG stream; 503 when `PTZ_CAMERA_STREAM_MAX_CLIENTS` (default 2) viewers are connected |

`GET /api/status` also includes the `camera` status. The stream runs on its own HTTP server so long-lived connections do not occupy the main server's sockets or delay pan/tilt requests. Example: `curl -o photo.jpg http://ptz-hub.local/api/camera/snapshot.jpg`.

Kconfig options are under **PTZ Hub camera**: SCCB port, pins and frequency, optional reset/power-down GPIOs (default none), JPEG quality, stream port, maximum viewers and maximum frame rate. Any future I2C user on GPIO7/8 (audio codec, touch) must share the camera's I2C bus rather than create a second instance.

## User-reported baseline validation (2026-11-28)

- ESP-IDF 6.1, ESP32-P4 target: build completed.
- Application binary: `0x2f1b0` bytes; factory partition: `0x100000` bytes.
- Active build directory: `build/default`.
- Flash failed: connected chip revision v1.3, bootloader image revision range v3.1–v3.99. Do not bypass revision checks.
- Configured flash size was 2 MB; physical flash capacity was not established by this log.
- No runtime validation or peripheral initialization has been demonstrated.

## Verified startup-only hardware validation (2026-11-28)

- ESP-IDF v5.5.5: `idf.py build` completed in `build`.
- The explicitly selected serial device was identified as ESP32-P4 revision v1.3; `esptool flash_id` detected 16 MB flash.
- Both initial images required v3.1-v3.99. The supported early-silicon configuration was applied to the local, ignored `sdkconfig`: `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` and `CONFIG_ESP32P4_REV_MIN_100=y`. Shared defaults remain unchanged.
- After rebuilding, both image headers supported v1.0-v1.99. No revision-check override was used. These images do not support v3.x chips.
- Application binary: `0x31830` bytes; factory partition: `0x100000` bytes, with 81% free.
- Flashing completed with verified hashes. A bounded serial monitor captured `ESP32-P4 project bootstrap`, `No peripherals initialized`, and the return from `app_main()`.
- The startup log warned that detected flash capacity exceeds the image's 2 MB configuration. No flash-layout expansion or PSRAM configuration was performed.
- Wi-Fi, captive portal, mDNS and servo control were not part of this startup-only validation (see the networking validation below).

## Verified networking hardware validation (2026-11-28)

- ESP-IDF v5.5.5, `esp_hosted` 3.1.0, `esp_wifi_remote` 1.6.5, `mdns` 1.15.1: `idf.py build` completed; application `0xb0130` bytes in a `0x177000` factory partition (53% free). The only compiler warning is inside the managed `esp_hosted` component.
- `idf.py flash` without `-p` auto-detected the ESP32-P4 v1.3 board on `/dev/ttyACM0`; all three images verified. Image revision range v1.0–v1.99.
- Boot log: SDIO 4-bit 40 MHz link up with the ESP32-C6; `host=3.1.0 coprocessor=3.1.0 (match)`. Wi-Fi init passes `nvs_enable=0` because the C6 firmware does not initialize NVS (otherwise `ESP_ERR_NVS_NOT_INITIALIZED`).
- With no credentials the portal opened; a phone joined the open AP, was redirected by the captive-portal probes, submitted credentials, and the hub obtained a LAN IP.
- After reflash and reboot, stored credentials connected within about 4 s. From a LAN host, `ptz-hub.local` resolved via mDNS, `avahi-browse` listed the `_http._tcp` service with `path=/`, and `GET /` and `GET /api/status` returned 200.
- Not tested: sustained operation, the portal reopening after an access-point outage, and WPA3-only networks.

For a verified v1.x board using an SDK with this option, run `idf.py menuconfig` and select **Component config > Hardware Settings > Chip revision > Select ESP32-P4 revisions <3.0**, then choose minimum revision **v1.0**. See [Espressif's early-silicon guidance](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/system.html#does-esp-idf-v5-5-3-support-esp32-p4-v1-3). Rebuild and check both image revision ranges before flashing. Do not use this setting for a v3.x board.

## Verified pan/tilt validation (2026-11-28)

- ESP-IDF v5.5.5: `idf.py build` completed with no project warnings; application `0xb8bf0` bytes in a `0x177000` factory partition (51% free). `idf.py flash` auto-detected the board (`/dev/ttyACM1` after re-enumeration; same USB serial `80:F1:B2:D2:BC:C3`); hashes verified.
- Boot log: `ptz: pan GPIO5, tilt GPIO4, 50 Hz; outputs released until the first command`; after a configuration change, `ptz: loaded stored configuration` on the next boot.
- API tests over the LAN: released at boot (`pulse_us` 0); `move` ramped at the configured speed and reported the expected pulse widths (e.g. 120° → 1833 µs, 180° → 2500 µs, inverted tilt with 600–2400 µs at 60° → 1800 µs); out-of-range targets clamped; invalid numbers, oversized nudges and inconsistent limits returned 400; `release` returned to 0 µs.
- Headless Chrome: `/ptz` nudge, home, arrow keys, invalid-config message, restore defaults and release updated the page without navigation; with JavaScript disabled, the same forms worked through 303 redirects.
- Not verified: physical servo movement or the GPIO waveform (no servo or oscilloscope observation was reported), sustained operation, and behaviour under servo supply brown-out.

## Verified camera validation (2026-11-28)

- ESP-IDF v5.5.5: `idf.py build` completed with no project warnings; application `0x1229c0` bytes in a `0x177000` factory partition (23% free). Image revision range v1.0–v1.99. `idf.py flash` auto-detected the board on `/dev/ttyACM0` (USB serial `80:F1:B2:D2:BC:C3`, ESP32-P4 v1.3); hashes verified.
- Boot log: `esp_psram: Found 32MB PSRAM device`, `Speed: 200MHz`, memory test OK; `ov5647: Detected Camera sensor PID=0x5647`; `camera: OV5647 detected: 1280x960 RGBP, 45 fps, mode MIPI_2lane_24Minput_RAW10_1280x960_binning_45fps`; Wi-Fi, mDNS and pan/tilt started as before.
- LAN tests: `/api/camera` reported `ready`; snapshots returned 200 `image/jpeg`, 1280×960 baseline JPEG of about 175 KB in about 0.23 s; `?download=1` set the attachment header. One stream viewer received about 7 fps (about 10 Mbit/s); two concurrent viewers about 4.7 fps each; a third viewer got 503; the viewer count returned to 0 after disconnect. `GET /api/ptz` answered in about 30 ms while two streams were active.
- Headless Chrome: the combined page switched to the live stream at 1280 and 390 px widths without script errors, an arrow key nudged pan by 5°, and with JavaScript disabled the page showed the still image.
- Observed image quality: in the dim test scene the image was dark with a green tint; the default OV5647 IPA configuration in `esp_cam_sensor` 2.7.0 contains no AWB or AGC section. Colour accuracy under normal lighting was not assessed.
- Not tested: the other enabled sensors, behaviour on hot-plug or sensor removal, sustained streaming, and streaming while the setup portal is active.

## Web UI preference

For standalone non-actuating interfaces, use responsive HTML/CSS without a JavaScript application framework. Evaluate native browser APIs or a small HTML-fragment library for partial updates. See [AGENTS.md](AGENTS.md). An independent, offline [UI prototype](ui-prototype/README.md) is available for evaluating responsive components, partial DOM updates, and mock-only camera observation and manual framing with synthetic data. The offline prototype also supports browser-local display preferences and a reset action, with standalone preference tests. No firmware integration or frontend dependency is included.

The offline display prototype now also synchronizes appearance preferences across same-origin tabs using native browser storage events. This remains separate from the firmware.

The independent UI prototype also includes a local browser display diagnostic report and JSON export, with unit cases for report normalization. It does not report ESP32 hardware status or communicate with the device.

The offline prototype can also export and import display preferences using a local JSON file.

On the firmware page `/ptz`, open **Camera and streaming settings**. The shared JPEG encoder accepts quality 10–100, a rate limit of 1–30 fps, and native or half-sized output for both snapshots and MJPEG. The low-bandwidth preset selects half width and height (640×480 from 1280×960), quality 45 and a limit of 8 fps. It reduces the pixels to encode and transmit while keeping the sensor mode fixed. Encoded settings are saved together in NVS. Separate live sensor controls appear when the driver supports querying and reading them. Sensor changes apply to the running session and automatic exposure can override manual values.

Send form-encoded `quality`, `fps` and `scale` (1 or 2) together to `POST /api/camera/settings`, or send one supported sensor `control` and integer `value`. Success redirects to the page. Read `jpeg_quality`, `fps_limit`, `scale` and `last_jpeg_bytes` from `GET /api/camera` to compare profiles.
