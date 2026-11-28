# ESP32-P4 CAM PTZ HUB

Minimal ESP-IDF project foundation for the ESP32-P4. This initial revision only logs startup; it does not initialize peripherals or implement camera functions.

## Project files

- [PROJECT.md](PROJECT.md): existing project requirements.
- [HARDWARE.md](HARDWARE.md): existing hardware notes.
- [Board references](docks/ESP32-P4-Module-DEV-KIT): existing vendor materials.
- `main/`: minimal application entry point.
- `sdkconfig.defaults`: default chip target.
- `.vscode/`: portable editor and build-task configuration.

## Development setup

Install an ESP-IDF release supporting ESP32-P4 and its toolchain. The SDK version and installation path are not pinned by this bootstrap. A user-reported ESP-IDF 6.1 build succeeded; execution on hardware remains unverified.

In VS Code, open the repository root or `ESP32P4_CAM_PTZ_HUB.code-workspace`. Install the recommended Espressif ESP-IDF and Microsoft C/C++ extensions. Configure a local SDK using the ESP-IDF extension, select ESP32-P4 as the device target and select the serial port. The native ESP-IDF sidebar provides build, flash and monitor commands. Custom VS Code tasks require `idf.py` in the environment inherited by VS Code; launch VS Code from an activated ESP-IDF shell if necessary.

From an activated ESP-IDF shell, in the repository root:

```sh
idf.py build
idf.py size
```

For an explicitly selected development board and serial port, replace `/dev/ttyACM0` with the actual port:

```sh
idf.py -p /dev/ttyACM0 flash monitor
```

The default build task is available via Ctrl+Shift+B. IntelliSense uses the compilation database produced by the first configure/build. Use the extension to choose the board-specific debug configuration rather than assuming a JTAG interface.

## Scope and status

This revision is an inert development scaffold only. Board pin assignments, flash/PSRAM settings, sensor support, networking and all peripheral drivers remain unimplemented and unverified. Any subsequent camera work must be limited to standalone observation, photography and manual camera framing, with no weapon or firing integration.

Do not expose unauthenticated interfaces to untrusted networks.

## User-reported baseline validation (2026-11-28)

- ESP-IDF 6.1, ESP32-P4 target: build completed.
- Application binary: `0x2f1b0` bytes; factory partition: `0x100000` bytes.
- Active build directory: `build/default`.
- Flash failed: connected chip revision v1.3, bootloader image revision range v3.1–v3.99. Do not bypass revision checks.
- Configured flash size was 2 MB; physical flash capacity was not established by this log.
- No runtime validation or peripheral initialization has been demonstrated.

## Web UI preference

For standalone non-actuating interfaces, use responsive HTML/CSS without a JavaScript application framework. Evaluate native browser APIs or a small HTML-fragment library for partial updates. See [AGENTS.md](AGENTS.md). An independent, offline [UI prototype](ui-prototype/README.md) is available for evaluating responsive components and partial DOM updates with synthetic data. No firmware integration or frontend dependency is included.
