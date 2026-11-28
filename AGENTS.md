# Development instructions

- Read PROJECT.md and HARDWARE.md for context; verify hardware details against the board references before making claims.
- Keep documentation in English. Use standard ESP-IDF CMake and the repository root as the build directory's parent.
- Keep the current scaffold inert; do not enable peripheral outputs or introduce weapon, firing, or automated aiming functionality. Limit camera work to standalone observation, photography and manual framing.
- Do not invent GPIO mappings, board revisions, dependency versions, or tested results. Keep SDK paths, ports and credentials local.
- Run `idf.py build` and report its actual result before claiming build success. Do not flash hardware without explicit selection of the intended device.
- Preserve existing documentation and update README when verified implementation changes occur.
- Keep generated build products out of version control; retain dependency lock files if introduced.

## Web UI constraints

- For standalone, non-actuating interfaces, prefer semantic HTML and responsive CSS; no JavaScript application frameworks or SPA runtime.
- Evaluate native browser APIs and CSS-only frameworks such as Bulma. HTMX may be evaluated as an optional JavaScript library, not a zero-JavaScript solution.
- Update individual UI sections without reloading the entire document. Keep static assets local; do not require a CDN or a frontend build tool.
- Prototype and compare with mock data only; do not integrate weapon, firing or automated aiming controls.
