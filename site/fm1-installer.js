// SPDX-License-Identifier: GPL-3.0-only
// NEXUS OS browser installer. Firmware transport/package checks use the pinned
// fm1-dock WebMIDI implementation; see vendor/fm1-dock/NOTICE.txt.
import { Updater } from "./vendor/fm1-dock/install/fm1ota.js";
import { NOT_DEVICE } from "./vendor/fm1-dock/install/ports.js";
import { checkPackage, installOn, findDock } from "./vendor/fm1-dock/install/fm1install.js";

export const PACKAGE = Object.freeze({
  file: "nexus-os-fm1-preview.fwsc",
  product: "FM-1_921",
  size: 611118,
  sha256: "bdbcd07db557fd773b74c85c354b1bf7ab653c0d67735fc07e453cd62b80dc26"
});
export function isSupportedIdentity(id) {
  return !!id && (id.model === "FM-1" || (id.model === "ota-FM-1" && id.text === "ota-" + PACKAGE.product));
}
export function singleDeviceAccess(access) {
  const ports = (map) => {
    const live = new Map();
    map.forEach((p, key) => { if (p.state !== "disconnected" && !NOT_DEVICE.test(p.name || "")) live.set(key, p); });
    // Refuse ambiguous targets; the getters follow the same single device after its loader restart.
    return live.size === 1 ? live : new Map();
  };
  return {get inputs(){return ports(access.inputs)}, get outputs(){return ports(access.outputs)}};
}
export async function identify(access) {
  if (access.inputs.size !== 1 || access.outputs.size !== 1) throw new Error("Connect only one FM1 and disconnect other physical MIDI devices.");
  const up = new Updater(access);
  const dev = await up.find();
  if (!dev) throw up.missing("No supported FM1 update identity detected. Check cable and close other MIDI applications.");
  const id = dev.id;
  dev.link.close();
  if (!isSupportedIdentity(id)) throw new Error("Unsupported device or different update loader: " + id.text);
  return id;
}
export async function validateFirmware(raw) {
  if (raw.length !== PACKAGE.size) throw new Error("Firmware package size mismatch.");
  return checkPackage(raw, PACKAGE);
}
async function inspectResident(access) {
  const found = await findDock(access);
  if (!found) return null;
  try {
    const info = await found.dock.info();
    const modules = await found.dock.modules();
    return {info, modules, hello: found.hello};
  } finally { found.dock.close(); }
}
export function verifiedResident(resident) {
  return resident?.info?.board === "fm1" && resident.info.version === "NEXUS OS 0.1" &&
    resident.hello?.abi === 2 &&
    ["SINE", "KEYS"].every(name => resident.modules.some(m => m.name === name && m.state === "ok"));
}
function bind() {
  const byId = id => document.getElementById(id);
  const connect = byId("fm1-connect"), install = byId("fm1-install"), backup = byId("fm1-backup");
  const device = byId("fm1-device"), status = byId("fm1-status"), progress = byId("fm1-progress");
  let midi = null, access = null, connected = null, busy = false, writing = false;
  const say = (message, level = "") => { status.textContent = message; status.dataset.level = level; };
  const state = () => {
    connect.disabled = busy || !navigator.requestMIDIAccess || !window.isSecureContext;
    install.disabled = busy || !connected || !backup.checked;
    backup.disabled = busy;
  };
  const disconnected = () => {
    if (busy) return; // the loader intentionally disconnects/reconnects
    connected = null;
    backup.checked = false;
    device.textContent = "Device connection changed. Reconnect before installing.";
    state();
  };
  connect.addEventListener("click", async () => {
    if (busy) return;
    busy = true; connected = null; state();
    try {
      if (!midi) {
        midi = await navigator.requestMIDIAccess({sysex:true});
        if (!midi.sysexEnabled) throw new Error("SysEx permission is required.");
        midi.onstatechange = disconnected;
        access = singleDeviceAccess(midi);
      }
      say("Reading device identity…");
      const id = await identify(access);
      if (id.model === "FM-1") {
        const resident = await inspectResident(access);
        if (resident?.info && (resident.info.board !== "fm1" || resident.info.flashId === "B36014"))
          throw new Error("This resident reports an unsupported board or newer flash chip. Installation blocked.");
      }
      connected = id;
      device.textContent = "Connected · " + id.text;
      say("Identity checked. Confirm your full backup and supported flash chip.", "ok");
    } catch (error) {
      device.textContent = "No compatible FM1 confirmed.";
      say(error.message || String(error), "error");
    } finally { busy = false; state(); }
  });
  backup.addEventListener("change", state);
  install.addEventListener("click", async () => {
    if (busy || !connected || !backup.checked) return;
    busy = true; writing = false; state();
    progress.hidden = false; progress.value = 0;
    try {
      const id = await identify(access);
      if (id.text !== connected.text) throw new Error("Device identity changed. Reconnect first.");
      say("Downloading and validating firmware…");
      const response = await fetch(new URL("./firmware/" + PACKAGE.file, import.meta.url), {cache:"no-cache"});
      if (!response.ok) throw new Error("Firmware download failed: HTTP " + response.status);
      const pkg = await validateFirmware(new Uint8Array(await response.arrayBuffer()));
      progress.value = 1;
      const result = await installOn(access, pkg, "NEXUS OS Preview #2",
        async question => {
          if (!backup.checked || !window.confirm(question + "\n\nThis is a development preview. Keep your FM1 connected while it writes.")) return false;
          const checked = await identify(access);
          if (checked.text !== id.text) throw new Error("Device changed during confirmation. No write started.");
          writing = true;
          return true;
        },
        (kind, value) => {
          const stages = {
            start: [1,"Preparing update loader"], verify: [1,"Transferring update loader"],
            loader: [2,"Waiting for update loader"], write: [2,"Writing firmware"],
            reboot: [3,"Restarting FM1"], done: [3,"Verifying resident OS"]
          };
          const [n,label] = stages[kind] || [progress.value,kind];
          progress.value = n;
          say(label + (kind === "write" && Number.isInteger(value) ? " · " + value + " requests" : "") + "… Keep USB connected.");
        });
      if (!result) { say("Installation cancelled. No update started."); return; }
      const resident = await inspectResident(access);
      if (!verifiedResident(resident)) throw new Error("Updater completed, but NEXUS OS version/SINE/KEYS could not be verified. Inspect the FM1 before attempting another update.");
      progress.value = 4;
      say("Verified: NEXUS OS 0.1 with SINE and KEYS. Test the HOME selector on your FM1.", "ok");
      device.textContent = "Connected · NEXUS OS 0.1";
    } catch(error) {
      say((writing ? "Update not fully confirmed. " : "") + (error.message || String(error)) +
        (writing ? " Check the FM1 screen and recovery guide before retrying." : ""), "error");
    } finally { writing = false; connected = null; busy = false; backup.checked = false; state(); }
  });
  window.addEventListener("beforeunload", event => { if (writing) {event.preventDefault(); event.returnValue = "";} });
  if (!navigator.requestMIDIAccess || !window.isSecureContext) say("Web MIDI SysEx requires secure HTTPS and desktop Chrome or Edge.", "error");
  state();
}
if (typeof document !== "undefined") bind();
