# Development instructions

- Read PROJECT.md and HARDWARE.md for context; verify hardware details against the board references before making claims.
- Keep documentation in English. Use standard ESP-IDF CMake and the repository root as the build directory's parent.
- Do not enable peripheral outputs except the manually commanded pan/tilt servo signals (GPIO5 pan, GPIO4 tilt) used for camera framing. Do not introduce weapon, firing, automated aiming or automatic tracking-driven positioning. Limit camera work to standalone observation, photography, visual tracking of a user-selected image region, and manual framing; do not add image analysis that drives pan/tilt. The camera uses the shared I2C bus on GPIO7/8 (SCCB); future I2C users must share it.
- Do not invent GPIO mappings, board revisions, dependency versions, or tested results. Keep SDK paths, ports and credentials local.
- Run `idf.py build` and report its actual result before claiming build success. Do not flash hardware without explicit selection of the intended device.
- Preserve existing documentation and update README when verified implementation changes occur.
- Keep generated build products out of version control; retain dependency lock files if introduced.

## Web UI constraints

- For standalone, non-actuating interfaces, prefer semantic HTML and responsive CSS; no JavaScript application frameworks or SPA runtime.
- Evaluate native browser APIs and CSS-only frameworks such as Bulma. HTMX may be evaluated as an optional JavaScript library, not a zero-JavaScript solution.
- Update individual UI sections without reloading the entire document. Keep static assets local; do not require a CDN or a frontend build tool.
- Prototype and compare with mock data only; do not integrate weapon, firing or automated aiming controls.

## Proposed implementation for visual tracking on `/ptz`

1. Add an opt-in tracking mode to the firmware-served preview. Let the operator select a textured region by click or tap and cancel the selection. Draw a bounding box over the displayed image using normalized image coordinates so the overlay stays aligned after resizing or letterboxing.
2. For the first implementation, sample JPEGs sequentially from the existing same-origin snapshot endpoint. Pause the MJPEG viewer during tracking, display each sampled frame with its own result, and keep at most one request in flight. Pause sampling when the page is hidden and restore the regular preview on exit.
3. In the browser, compare a small grayscale template from the selected region against a bounded neighborhood in each new frame. Reject low-texture selections and ambiguous matches. Display “Tracking lost” and clear the box when the match fails or frames stop arriving. Require a fresh selection to resume.
4. Keep selection, image data and tracking state local to the page. Tracking updates only the preview overlay and status text. Pan and tilt accept explicit operator commands.
5. Validate first with synthetic frames covering translation, occlusion, similar-looking regions and resize. On the firmware page, verify cancellation during a pending snapshot, recovery after a camera error, and zero PTZ commands during tracking. Measure snapshot rate and responsiveness on the OV5647 board before documenting performance.
