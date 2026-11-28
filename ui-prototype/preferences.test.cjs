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

const results = runTests(createPreferences);
for (const result of results) console.log("PASS " + result);
console.log(results.length + " tests passed");
