"use strict";

(() => {
  const byId = (id) => document.getElementById(id);
  const root = document.documentElement;
  let sample = 0;
  const frame = { x: 0, y: 0 };
  const report = (message) => { byId("activity").textContent = message; };
  let storage;
  try { storage = window.localStorage; } catch (_) { storage = null; }
  const preferences = createPreferences(storage);
  let display = preferences.load();

  const applyDisplay = () => {
    byId("theme").value = display.theme;
    byId("density").value = display.density;
    byId("show-note").checked = display.showNote;
    if (display.theme === "system") delete root.dataset.theme;
    else root.dataset.theme = display.theme;
    root.dataset.density = display.density;
    byId("note").hidden = !display.showNote;
  };

  const updateDisplay = (change) => {
    display = { ...display, ...change };
    applyDisplay();
    const saved = preferences.save(display);
    byId("preferences-status").textContent = saved
      ? "Display settings saved in this browser."
      : "Browser storage unavailable; changes apply to this session.";
  };

  applyDisplay();

  const mediaPreference = (query) => {
    try { return window.matchMedia(query).matches; } catch (_) { return null; }
  };
  const refreshDiagnostics = () => {
    let storageReadable = false;
    try {
      if (storage) { void storage.length; storageReadable = true; }
    } catch (_) { /* Storage may be blocked by the browser. */ }
    let cssGrid = null;
    try { cssGrid = window.CSS.supports("display", "grid"); } catch (_) { /* Unknown support. */ }
    const result = buildDisplayReport({
      width: window.innerWidth, height: window.innerHeight,
      ...display,
      systemDark: mediaPreference("(prefers-color-scheme: dark)"),
      reducedMotion: mediaPreference("(prefers-reduced-motion: reduce)"),
      cssGrid, storageReadable
    });
    const json = JSON.stringify(result, null, 2);
    byId("diagnostics-output").textContent = json;
    byId("diagnostics-status").textContent = "Local report refreshed.";
    return json;
  };

  const downloadJson = (json, filename) => {
    const blob = new Blob([json], { type: "application/json" });
    const url = URL.createObjectURL(blob);
    const link = document.createElement("a");
    link.href = url;
    link.download = filename;
    document.body.appendChild(link);
    try { link.click(); }
    finally { link.remove(); window.setTimeout(() => URL.revokeObjectURL(url), 1000); }
  };

  byId("diagnostics-refresh").addEventListener("click", refreshDiagnostics);
  byId("diagnostics-export").addEventListener("click", () => {
    try {
      downloadJson(refreshDiagnostics() + "\n", "display-diagnostics.json");
      byId("diagnostics-status").textContent = "JSON download requested.";
    } catch (_) {
      byId("diagnostics-status").textContent = "Download unavailable. You can select and copy the report.";
    }
  });
  refreshDiagnostics();

  window.addEventListener("storage", (event) => {
    const next = preferences.readStorageEvent(event);
    if (next === null) return;
    display = next;
    applyDisplay();
    byId("preferences-status").textContent = "Display settings synchronized from browser storage.";
  });

  const updateFrame = () => {
    root.style.setProperty("--frame-x", frame.x + "px");
    root.style.setProperty("--frame-y", frame.y + "px");
    byId("frame-position").textContent = "Mock framing offset: " + frame.x + ", " + frame.y;
    byId("frame-up").disabled = frame.y <= -32;
    byId("frame-down").disabled = frame.y >= 32;
    byId("frame-left").disabled = frame.x <= -32;
    byId("frame-right").disabled = frame.x >= 32;
  };

  byId("refresh").addEventListener("click", () => {
    sample += 1;
    byId("number").textContent = String(sample);
    byId("state").textContent = sample % 2 ? "Sample A" : "Sample B";
    report("Updated local sample " + sample + ".");
  });

  byId("camera-source").addEventListener("change", (event) => {
    const source = event.target.selectedOptions[0].textContent;
    byId("source-label").textContent = "Sample: " + source;
    report("Selected the " + source + " mock input.");
  });

  document.querySelectorAll("[data-frame]").forEach((button) => {
    button.addEventListener("click", () => {
      const step = 8;
      switch (button.dataset.frame) {
        case "up": frame.y = Math.max(-32, frame.y - step); break;
        case "down": frame.y = Math.min(32, frame.y + step); break;
        case "left": frame.x = Math.max(-32, frame.x - step); break;
        case "right": frame.x = Math.min(32, frame.x + step); break;
      }
      updateFrame();
      report("Updated mock framing only.");
    });
  });

  byId("frame-reset").addEventListener("click", () => {
    frame.x = 0;
    frame.y = 0;
    updateFrame();
    report("Reset mock framing.");
  });

  byId("theme").addEventListener("change", (event) => {
    updateDisplay({ theme: event.target.value });
    report("Display theme changed.");
  });

  byId("density").addEventListener("change", (event) => {
    updateDisplay({ density: event.target.value });
    report("Layout density changed.");
  });

  byId("show-note").addEventListener("change", (event) => {
    updateDisplay({ showNote: event.target.checked });
    report("Component note preference changed.");
  });

  const preferencesStatus = byId("preferences-status");
  byId("export-display").addEventListener("click", () => {
    try {
      downloadJson(preferences.exportJson(display), "display-preferences.json");
      preferencesStatus.textContent = "Settings download requested.";
    } catch (_) {
      preferencesStatus.textContent = "Settings download unavailable.";
    }
  });

  const fileInput = byId("display-file");
  const importButton = byId("import-display");
  importButton.addEventListener("click", () => fileInput.click());
  fileInput.addEventListener("change", async () => {
    const file = fileInput.files[0];
    fileInput.value = "";
    if (!file) return;
    if (file.size > 4096) {
      preferencesStatus.textContent = "Choose a settings file of 4 KB or less.";
      return;
    }
    importButton.disabled = true;
    try {
      const imported = preferences.parseImport(await file.text());
      if (imported === null) {
        preferencesStatus.textContent = "Invalid or unsupported display settings file.";
        return;
      }
      updateDisplay(imported);
      report("Imported display settings.");
    } catch (_) {
      preferencesStatus.textContent = "Unable to read the display settings file.";
    } finally {
      importButton.disabled = false;
    }
  });

  byId("reset-display").addEventListener("click", () => {
    display = preferences.defaults();
    applyDisplay();
    byId("preferences-status").textContent = preferences.reset()
      ? "Saved display settings cleared."
      : "Display settings reset for this session; browser storage unavailable.";
    report("Reset display preferences.");
  });
})();
