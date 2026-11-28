"use strict";

const buildDisplayReport = require("./diagnostics.js");

function runDiagnosticsTests(build) {
  const passed = [];
  const check = (name, fn) => { if (!fn()) throw new Error(name); passed.push(name); };
  const sample = { width: 390, height: 844, theme: "dark", density: "compact", showNote: false, systemDark: true, reducedMotion: false, cssGrid: true, storageReadable: true };
  check("schema and scope", () => build(sample).schema === 1 && build(sample).scope === "offline-ui");
  check("viewport values", () => build(sample).viewport.width === 390 && build(sample).viewport.height === 844);
  check("unknown input values", () => build({ width: Infinity, height: -1, theme: "other", density: "other" }).viewport.width === null && build({ height: -1 }).viewport.height === null && build({theme:"other",density:"other"}).preferences.theme === null && build({density:"other"}).preferences.density === null);
  check("boolean values preserved", () => build(sample).preferences.showNote === false && build(sample).preferences.systemDark === true);
  check("missing fields are unknown", () => build(null).capabilities.cssGrid === null && build().preferences.reducedMotion === null);
  check("rejects coerced types", () => build({width:"390",cssGrid:"true",showNote:1}).viewport.width === null && build({cssGrid:"true"}).capabilities.cssGrid === null && build({showNote:1}).preferences.showNote === null);
  check("rounds fractional viewport", () => build({width:390.4,height:844.8}).viewport.height === 845 && build({width:390.4}).viewport.width === 390);
  check("excludes unsolicited private fields", () => !JSON.stringify(build({...sample, token:"secret", url:"private", userAgent:"private"})).includes("private") && !JSON.stringify(build({...sample,token:"secret"})).includes("secret"));
  check("report is independent of input mutation", () => {const x={...sample};const result=build(x);x.width=0;return result.viewport.width===390;});
  check("serializable JSON", () => JSON.parse(JSON.stringify(build(sample))).preferences.density === "compact");
  return passed;
}

const results = runDiagnosticsTests(buildDisplayReport);
for (const name of results) console.log("PASS " + name);
console.log(results.length + " tests passed");
