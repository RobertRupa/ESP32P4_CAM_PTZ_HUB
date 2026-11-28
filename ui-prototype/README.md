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
- Local sample updates without navigation or full-page reload.
- Synthetic camera preview with sample input selection and bounded manual framing controls; all changes stay local.
- Accessible labels, keyboard focus and live status messages.
- No dependencies, network requests, build tool or application framework.

## Validation
Browser rendering, source selection, manual framing and narrow-screen layout were checked in the integrated browser. Device integration has not been tested. No ESP-IDF source or build configuration changed.
