"use strict";

(() => {
  const byId = (id) => document.getElementById(id);
  const root = document.documentElement;
  let sample = 0;
  const report = (message) => { byId("activity").textContent = message; };

  byId("refresh").addEventListener("click", () => {
    sample += 1;
    byId("number").textContent = String(sample);
    byId("state").textContent = sample % 2 ? "Sample A" : "Sample B";
    report("Updated local sample " + sample + ".");
  });

  byId("theme").addEventListener("change", (event) => {
    const value = event.target.value;
    if (value === "system") delete root.dataset.theme;
    else root.dataset.theme = value;
    report("Display theme changed.");
  });

  byId("density").addEventListener("change", (event) => {
    root.dataset.density = event.target.value;
    report("Layout density changed.");
  });

  byId("show-note").addEventListener("change", (event) => {
    byId("note").hidden = !event.target.checked;
    report("Component note preference changed.");
  });
})();
