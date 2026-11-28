"use strict";

function buildDisplayReport(input) {
  const data = input && typeof input === "object" ? input : {};
  const size = n => typeof n === "number" && Number.isFinite(n) && n >= 0 ? Math.round(n) : null;
  const flag = n => typeof n === "boolean" ? n : null;
  return {
    schema: 1,
    scope: "offline-ui",
    viewport: { width: size(data.width), height: size(data.height) },
    preferences: {
      theme: ["system", "light", "dark"].includes(data.theme) ? data.theme : null,
      density: ["comfortable", "compact"].includes(data.density) ? data.density : null,
      showNote: flag(data.showNote),
      systemDark: flag(data.systemDark),
      reducedMotion: flag(data.reducedMotion)
    },
    capabilities: { cssGrid: flag(data.cssGrid), storageReadable: flag(data.storageReadable) }
  };
}

if (typeof module !== "undefined" && module.exports) module.exports = buildDisplayReport;
