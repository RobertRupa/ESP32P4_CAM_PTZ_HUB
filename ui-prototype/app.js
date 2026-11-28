"use strict";

(() => {
  const byId = (id) => document.getElementById(id);
  const root = document.documentElement;
  let sample = 0;
  const frame = { x: 0, y: 0 };
  const report = (message) => { byId("activity").textContent = message; };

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
