# Offline UI prototype

This independent design exercise uses synthetic content and does not interact with firmware, hardware, network services, cameras, tracking or actuators.

Open `index.html` directly in a browser, or serve this directory for local development:

```sh
python3 -m http.server 8080 --bind 127.0.0.1
```

Run the command from this directory and visit http://127.0.0.1:8080.

## Implemented
- Responsive grid and reusable panels.
- System/light/dark theme, density and note visibility controls.
- Browser-local persistence of display preferences, reset to defaults, and graceful handling of unavailable or invalid storage.
- Same-origin cross-tab synchronization of display preferences via native storage events. Unrelated keys and other storage areas are ignored.
- Local sample updates without navigation or full-page reload.
- Synthetic camera preview with sample input selection and bounded manual framing controls; all changes stay local.
- Accessible labels, keyboard focus and live status messages.
- No dependencies, network requests, build tool or application framework.

## Validation
Earlier browser rendering, source selection, manual framing and narrow-screen layout were checked in the integrated browser. Device integration has not been tested. No ESP-IDF source or build configuration changed.

## Display preferences tests

Run `node preferences.test.cjs` (Node.js is only an optional test runner, not a frontend dependency). The same eight storage and normalization test cases passed during preparation; the updated browser UI was not rendered or tested on hardware. Only theme, density and note visibility are persisted. No hardware settings or credentials are stored.

### Cross-tab synchronization

Serve the prototype on localhost and open the same URL in two tabs. Change a display preference in one tab, then verify that the other tab updates without reloading. Resetting preferences should restore both tabs. This works only when the browser permits shared local storage; direct `file:` URLs may behave differently. Nine synchronization unit cases passed during preparation; browser event delivery was not tested in this revision.

## Browser display diagnostics

The independent prototype includes a local diagnostic report with viewport size, theme and density preferences, reduced-motion preference, CSS Grid support, and storage read accessibility. Unknown values are represented as null. Refresh and JSON export are explicit local actions. No addresses, user-agent strings, credentials, camera data or firmware statistics are collected; no data is transmitted. Storage readability is not a guarantee that writes will succeed.

Run `node diagnostics.test.cjs` to check the report schema, normalization and exclusion of unexpected fields. Ten pure-function cases passed in the preparation runtime. Browser DOM and download behaviour have not yet been verified.

## Transfer display settings

Use **Export settings** to download `display-preferences.json`, then use **Import settings** in the destination browser. Version 1 carries the theme, density and note visibility. Import accepts files up to 4 KB and requires all three settings to be valid. Invalid files leave the current preferences intact. Successful imports use the existing browser storage and cross-tab synchronization. If storage is unavailable, settings apply only to the current page session.
