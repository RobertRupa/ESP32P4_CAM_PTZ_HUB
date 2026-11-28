"use strict";

function createPreferences(storage) {
  const key = "embedded-ui.display.v1";
  const defaults = { theme: "system", density: "comfortable", showNote: true };
  function normalize(value) {
    const p = value && typeof value === "object" ? value : {};
    return {
      theme: ["system", "light", "dark"].includes(p.theme) ? p.theme : defaults.theme,
      density: ["comfortable", "compact"].includes(p.density) ? p.density : defaults.density,
      showNote: typeof p.showNote === "boolean" ? p.showNote : defaults.showNote
    };
  }
  function load() {
    try { return normalize(JSON.parse(storage.getItem(key))); }
    catch (_) { return normalize(null); }
  }
  function save(value) {
    const data = normalize(value);
    try { storage.setItem(key, JSON.stringify(data)); return true; }
    catch (_) { return false; }
  }
  function reset() {
    try { storage.removeItem(key); return true; }
    catch (_) { return false; }
  }
  function readStorageEvent(event) {
    if (!storage || !event || event.storageArea !== storage) return null;
    if (event.key !== key && event.key !== null) return null;
    // Read current storage rather than replaying possibly stale queued event data.
    return load();
  }
  return { load, save, reset, readStorageEvent, defaults: () => normalize(null) };
}

if (typeof module !== "undefined" && module.exports) module.exports = createPreferences;
