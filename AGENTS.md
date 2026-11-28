# Development instructions

- Read PROJECT.md and HARDWARE.md for context; verify hardware details against the board references before making claims.
- Keep documentation in English. Use standard ESP-IDF CMake and the repository root as the build directory's parent.
- Keep the current scaffold inert; do not enable peripheral outputs or introduce weapon, firing, or automated aiming functionality. Limit camera work to standalone observation, photography and manual framing.
- Do not invent GPIO mappings, board revisions, dependency versions, or tested results. Keep SDK paths, ports and credentials local.
- Run `idf.py build` and report its actual result before claiming build success. Do not flash hardware without explicit selection of the intended device.
- Preserve existing documentation and update README when verified implementation changes occur.
- Keep generated build products out of version control; retain dependency lock files if introduced.
