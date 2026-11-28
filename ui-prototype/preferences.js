"use strict";

function createPreferences(storage) {
  const key = "embedded-ui.display.v1";
  const defaults = { theme: "system", density: "comfortable", showNote: true };
  const themes = ["system", "light", "dark"];
  const densities = ["comfortable", "compact"];
  function normalize(value) {
    const p = value && typeof value === "object" ? value : {};
    return {
      theme: themes.includes(p.theme) ? p.theme : defaults.theme,
      density: densities.includes(p.density) ? p.density : defaults.density,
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
  function exportJson(value) {
    return JSON.stringify({ version: 1, ...normalize(value) }, null, 2) + "\n";
  }
  function parseImport(json) {
    let data;
    try { data = JSON.parse(json); }
    catch (_) { return null; }
    if (!data || data.version !== 1 || !themes.includes(data.theme)
        || !densities.includes(data.density) || typeof data.showNote !== "boolean") {
      return null;
    }
    return normalize(data);
  }
  return { load, save, reset, readStorageEvent, exportJson, parseImport, defaults: () => normalize(null) };
}

if (typeof module !== "undefined" && module.exports) module.exports = createPreferences;
