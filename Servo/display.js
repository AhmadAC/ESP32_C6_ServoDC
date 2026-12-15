// ---------------------------------------------------------------------------
// Display settings: screen on/off and backlight 0-100 %  (firmware: "lcd on|off|bl N", "getlcd")
// ---------------------------------------------------------------------------
let lcdState = { on: true, bl: 100, mode: "" };
// Older firmware only knows "lcd bl 0|1" (raw pin level) and has no "lcd on|off" / "getlcd".
// It is detected from its error replies, after which the app talks to it in the old dialect.
let lcdLegacy = false;
let lcdLegacyNotified = false;
let lcdSliderDrag = false;
let lcdSendTimer = null;

// Called by ble.js for every "ERR:" line. Returns true when the error was an LCD one that was handled here
// (no toast, no full resync of servos / motors).
function handleLcdError(text) {
  const legacy =
    /unknown command 'getlcd'/.test(text) ||
    /lcd bl 0\|1/.test(text) ||
    /lcd info \| lcd test \| lcd bl 0\|1/.test(text);
  if (legacy) {
    lcdLegacy = true;
    if (!lcdLegacyNotified) {
      lcdLegacyNotified = true;
      showToast("ESP32 firmware is older than this app - reflash it for backlight dimming", "error");
    }
    renderDisplay();
    return true;
  }
  if (/PWM channel/.test(text)) {   // dimming not possible: firmware says so itself
    showToast("No free PWM channel - backlight is on/off only", "error");
    return true;
  }
  return false;
}

function lcdConnected() {
  return typeof isConnected !== "undefined" && isConnected;
}

function openDisplayModal() {
  const m = document.getElementById("display-modal");
  if (!m) return;
  renderDisplay();
  m.style.display = "flex";
  if (lcdConnected()) sendCommand("getlcd");
}

function closeDisplayModal() {
  const m = document.getElementById("display-modal");
  if (m) m.style.display = "none";
}

function renderDisplay() {
  const slider = document.getElementById("display-bl-slider");
  const label = document.getElementById("display-bl-value");
  const onBtn = document.getElementById("display-on-btn");
  const offBtn = document.getElementById("display-off-btn");
  const note = document.getElementById("display-note");
  if (slider && !lcdSliderDrag) slider.value = String(lcdState.bl);
  if (label) label.textContent = `${lcdState.bl}%`;
  if (onBtn) { onBtn.style.background = lcdState.on ? "#059669" : "#334155"; onBtn.style.opacity = lcdState.on ? "1" : "0.8"; }
  if (offBtn) { offBtn.style.background = lcdState.on ? "#334155" : "#dc2626"; offBtn.style.opacity = lcdState.on ? "0.8" : "1"; }
  if (note) {
    let txt;
    if (!lcdConnected()) txt = "Not connected - connect over BLE to change the display.";
    else if (lcdLegacy) txt = "Old firmware detected: it only supports backlight fully on or off (no dimming). Build and flash the current firmware from this project to get 1-99 %.";
    else if (lcdState.mode === "fallback") txt = "PWM channel unavailable - backlight is on/off only (all six PWM channels are in use by servos / motors).";
    else txt = lcdState.on ? "Screen is on." : "Screen is off (backlight off, panel asleep). It turns on again at every reboot.";
    note.textContent = txt;
    note.style.color = (lcdLegacy || lcdState.mode === "fallback") ? "#fbbf24" : "#94a3b8";
  }
}

function applyLcdSettings(text) {
  // LCDSET:on=1,bl=80,mode=pwm
  const m = /on=(\d+),bl=(\d+)/.exec(text);
  if (!m) return;
  lcdLegacy = false;
  const md = /mode=(\w+)/.exec(text);
  lcdState.mode = md ? md[1] : "";
  lcdState.on = m[1] === "1";
  lcdState.bl = Math.max(0, Math.min(100, parseInt(m[2], 10)));
  renderDisplay();
}

function displaySetPower(on) {
  if (!lcdConnected()) { showToast("Connect to the ESP32 first", "error"); return; }
  lcdState.on = on;
  renderDisplay();
  // Old firmware has no "lcd on|off": use the raw backlight pin instead.
  sendCommand(lcdLegacy ? (on ? "lcd bl 1" : "lcd bl 0") : (on ? "lcd on" : "lcd off"));
}

// Slider moved: update the label at once, send to the ESP32 at most every ~120 ms.
function displaySliderInput(v) {
  const val = Math.max(0, Math.min(100, parseInt(v, 10) || 0));
  lcdState.bl = val;
  const label = document.getElementById("display-bl-value");
  if (label) label.textContent = `${val}%`;
  if (!lcdConnected()) return;
  clearTimeout(lcdSendTimer);
  lcdSendTimer = setTimeout(() => sendCommand(lcdBlCommand(val)), 120);
}

function displaySetBrightness(val) {
  if (!lcdConnected()) { showToast("Connect to the ESP32 first", "error"); return; }
  lcdState.bl = val;
  lcdSliderDrag = false;
  renderDisplay();
  clearTimeout(lcdSendTimer);
  sendCommand(lcdBlCommand(val));
}

// New firmware: percent. Old firmware: raw pin level only (below 50 % = off, otherwise on).
function lcdBlCommand(val) {
  return lcdLegacy ? `lcd bl ${val >= 50 ? 1 : 0}` : `lcd bl ${val}`;
}
