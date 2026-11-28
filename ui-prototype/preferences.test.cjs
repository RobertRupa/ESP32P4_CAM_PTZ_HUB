"use strict";

const createPreferences = require("./preferences.js");

function runTests(factory) {
  const results = [];
  function check(name, fn) {
    fn();
    results.push(name);
  }
  function equal(actual, expected) {
    if (JSON.stringify(actual) !== JSON.stringify(expected)) {
      throw new Error("Expected " + JSON.stringify(expected) + ", got " + JSON.stringify(actual));
    }
  }
  function memory() {
    const data = new Map();
    return { getItem: k => data.get(k) ?? null, setItem: (k,v) => data.set(k,v), removeItem: k => data.delete(k) };
  }
  const base = { theme: "system", density: "comfortable", showNote: true };
  const custom = { theme: "dark", density: "compact", showNote: false };
  check("empty storage uses defaults", () => equal(factory(memory()).load(), base));
  check("saved settings survive a fresh instance", () => {
    const storage = memory();
    equal(factory(storage).save(custom), true);
    equal(factory(storage).load(), custom);
  });
  check("invalid fields are normalized independently", () => {
    const prefs = factory(memory());
    prefs.save({ theme: "invalid", density: "compact", showNote: "false", unknown: 1 });
    equal(prefs.load(), { theme: "system", density: "compact", showNote: true });
  });
  check("malformed JSON is ignored", () => equal(factory({ getItem: () => "{" }).load(), base));
  check("unexpected primitive JSON is ignored", () => equal(factory({ getItem: () => "42" }).load(), base));
  check("storage access failure is nonfatal", () => {
    const fail = () => { throw new Error("storage blocked"); };
    const prefs = factory({ getItem: fail, setItem: fail, removeItem: fail });
    equal(prefs.load(), base); equal(prefs.save(custom), false); equal(prefs.reset(), false);
  });
  check("reset restores defaults on next load", () => {
    const prefs = factory(memory());
    prefs.save(custom); equal(prefs.reset(), true); equal(prefs.load(), base);
  });
  check("default objects are independent", () => {
    const prefs = factory(memory()); prefs.defaults().theme = "dark"; equal(prefs.defaults(), base);
  });
  return results;
}

function testSync(factory) {
  const results = [];
  function check(name, fn) { fn(); results.push(name); }
  function eq(a,b) { if(JSON.stringify(a)!==JSON.stringify(b)) throw Error("Expected "+JSON.stringify(b)+", got "+JSON.stringify(a)); }
  const key = "embedded-ui.display.v1";
  const baseline = {theme:"system",density:"comfortable",showNote:true};
  const custom = {theme:"dark",density:"compact",showNote:false};
  const map=new Map();
  const storage={getItem:k=>map.get(k)??null,setItem:(k,v)=>map.set(k,v),removeItem:k=>map.delete(k)};
  const first=factory(storage),second=factory(storage);
  const event=(k=key,area=storage)=>({key:k,storageArea:area});
  check("shared storage update",()=>{first.save(custom);eq(second.readStorageEvent(event()),custom);});
  check("unrelated key ignored",()=>eq(second.readStorageEvent(event("other")),null));
  check("other storage area ignored",()=>eq(second.readStorageEvent(event(key,{})),null));
  check("missing event ignored",()=>eq(second.readStorageEvent(null),null));
  check("reset synchronized",()=>{first.reset();eq(second.readStorageEvent(event()),baseline);});
  check("clear event synchronized",()=>{first.save(custom);map.clear();eq(second.readStorageEvent(event(null)),baseline);});
  check("stale event payload ignored",()=>{first.save(custom);eq(second.readStorageEvent({...event(),newValue:JSON.stringify(baseline)}),custom);});
  check("malformed storage synchronized safely",()=>{storage.setItem(key,"{");eq(second.readStorageEvent(event()),baseline);});
  check("no storage ignored",()=>eq(factory(null).readStorageEvent(event(key,null)),null));
  return results;
}

const results = [...runTests(createPreferences), ...testSync(createPreferences)];
for (const result of results) console.log("PASS " + result);
console.log(results.length + " tests passed");

const assert = require("node:assert/strict");
const transfer = createPreferences(null);
const settings = { theme: "dark", density: "compact", showNote: false };
const exported = transfer.exportJson({ ...settings, unrelated: "discard" });
assert.deepEqual(JSON.parse(exported), { version: 1, ...settings });
assert.deepEqual(transfer.parseImport(exported), settings);
assert.deepEqual(transfer.parseImport(JSON.stringify({ version: 1, ...settings, extra: true })), settings);
for (const invalid of [
  "{", "null", "[]", JSON.stringify(settings),
  JSON.stringify({ ...settings, version: 2 }),
  JSON.stringify({ version: 1, ...settings, theme: "invalid" }),
  JSON.stringify({ version: 1, ...settings, density: "invalid" }),
  JSON.stringify({ version: 1, ...settings, showNote: "false" }),
  JSON.stringify({ version: 1, theme: "dark", density: "compact" })
]) {
  assert.equal(transfer.parseImport(invalid), null);
}
console.log("12 preference transfer checks passed");
