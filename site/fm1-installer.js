// SPDX-License-Identifier: GPL-3.0-only
// NEXUS OS browser installer. Firmware transport/package checks use the pinned
// fm1-dock WebMIDI implementation; see vendor/fm1-dock/NOTICE.txt.
import { Updater } from "./vendor/fm1-dock/install/fm1ota.js?v=connection2";
import { NOT_DEVICE, looksOurs, pairPorts, portKey } from "./vendor/fm1-dock/install/ports.js";
import { checkPackage, installOn, findDock } from "./vendor/fm1-dock/install/fm1install.js?v=connection2";

export const PACKAGE = Object.freeze({
  file: "nexus-os-fm1-NX02-P4.fwsc",
  product: "FM-1_921",
  size: 611118,
  sha256: "0abe7478d2753fe98dfefedd04f6e42f3c90690d13ea32385374e2f786cd5c89"
});
export function isSupportedIdentity(id) {
  return !!id && (
    (id.model === "FM-1" && /^FM-1_\d+$/.test(id.text) && !/^FM-1_80000\d\d$/.test(id.text)) ||
    (id.model === "ota-FM-1" && id.text === "ota-" + PACKAGE.product)
  );
}
const isLive = p => p && p.state !== "disconnected" && !NOT_DEVICE.test(p.name || "");
const live = map => [...map.values()].filter(isLive);
const keyFor = (i,o) => JSON.stringify([i.id,o.id]);
const likely = p => looksOurs(p) || /infekt|viral|hybrid/i.test((p.input.name || "")+" "+(p.output.name || ""));
// Every plausible input/output pairing, including an explicitly selectable fallback.
export function midiPairs(midi) {
  const ins=live(midi.inputs), outs=live(midi.outputs), result=new Map();
  const add=(i,o,guess=false)=>{
    const key=keyFor(i,o);
    if(!result.has(key)) result.set(key,{key,input:i,output:o,guess,
      name:i.name === o.name ? (i.name || "Unnamed MIDI") : (i.name || "Unnamed input")+" / "+(o.name || "Unnamed output")});
  };
  for(const i of ins) for(const o of outs) if(portKey(i.name) && portKey(i.name)===portKey(o.name)) add(i,o);
  for(const p of pairPorts(midi.inputs,midi.outputs)) if(isLive(p.input)&&isLive(p.output)&&!p.guess) add(p.input,p.output);
  if(ins.length===1 && outs.length===1) add(ins[0],outs[0]);
  for(const i of ins) for(const o of outs) add(i,o,true);
  return [...result.values()].sort((a,b)=>Number(b.guess===false)-Number(a.guess===false)||Number(likely(b))-Number(likely(a)));
}
// Only the verified pair is exposed to the updater. Re-enumeration is unlocked
// after confirmation, and excludes every unrelated port present at selection.
export function scopedAccess(midi, pair) {
  const otherIn=new Set(live(midi.inputs).filter(p=>p.id!==pair.input.id).map(p=>p.id));
  const otherOut=new Set(live(midi.outputs).filter(p=>p.id!==pair.output.id).map(p=>p.id));
  let restart=false;
  function currentPair() {
    const i=midi.inputs.get(pair.input.id), o=midi.outputs.get(pair.output.id);
    if(isLive(i)&&isLive(o)) return {input:i,output:o};
    if(!restart||isLive(i)||isLive(o)) return null;
    const ins=live(midi.inputs).filter(p=>!otherIn.has(p.id)), outs=live(midi.outputs).filter(p=>!otherOut.has(p.id));
    return ins.length===1&&outs.length===1?{input:ins[0],output:outs[0]}:null;
  }
  return {nexusRestricted:true,currentPair,startUpdate(){restart=true;},
    get inputs(){const p=currentPair();return p?new Map([[p.input.id,p.input]]):new Map()},
    get outputs(){const p=currentPair();return p?new Map([[p.output.id,p.output]]):new Map()}};
}
export async function identify(access) {
  if (access.inputs.size !== 1 || access.outputs.size !== 1) throw new Error("No single verified MIDI input/output pair. Reconnect and select the FM1 port.");
  const up = new Updater(access);
  const dev = await up.find(null,{wide:true});
  if (!dev) throw up.missing("No FM1 update identity from this port. Try a different MIDI port or close other MIDI applications.");
  const id = dev.id;
  dev.link.close();
  if (!isSupportedIdentity(id)) throw new Error("Unsupported firmware/device or different update loader: " + id.text + ". No write attempted.");
  if (id.flash === 0xB36014) throw new Error("FM1 detected with newer flash B36014. This preview is not validated for that chip. No write attempted.");
  return id;
}
export async function discover(midi, manual="") {
  const all=midiPairs(midi);
  if(!all.length) throw new Error("No USB MIDI input/output pair detected. Connect the FM1 using a data cable.");
  const chosen=manual ? all.filter(p=>p.key===manual) : all.filter(p=>!p.guess&&likely(p));
  const candidates=chosen.length?chosen:(!manual&&all.length===1?all:[]);
  if(!candidates.length) throw new Error("Select the FM1 MIDI port from the list and press Connect FM1.");
  if(candidates.length>8) throw new Error("Multiple MIDI ports found. Select the FM1 MIDI port from the list.");
  const found=[], errors=[];
  for(const pair of candidates) {
    const access=scopedAccess(midi,pair);
    try {const id=await identify(access);found.push({pair,access,id});} catch(e){errors.push(e.message||String(e));}
  }
  if(found.length===1) return found[0];
  if(found.length>1) throw new Error("More than one FM1 answered. Select the exact FM1 MIDI port.");
  throw new Error(errors.find(x=>/Unsupported|newer flash/i.test(x))||errors[0]||"No FM1 answered. Select another MIDI port.");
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
  return resident?.info?.board === "fm1" && resident.info.version === "NEXUS OS 0.2" &&
    resident.hello?.abi === 2 &&
    ["SINE", "KEYS"].every(name => resident.modules.some(m => m.name === name && m.state === "ok"));
}
function bind() {
  const byId = id => document.getElementById(id);
  const connect = byId("fm1-connect"), install = byId("fm1-install"), backup = byId("fm1-backup");
  const device = byId("fm1-device"), status = byId("fm1-status"), progress = byId("fm1-progress"), port = byId("fm1-port");
  let midi = null, access = null, connected = null, busy = false, writing = false;
  function fillPorts() {
    const value=port.value; const pairs=midi?midiPairs(midi):[];
    port.replaceChildren(new Option("Automatic detection",""),...pairs.map((p,i)=>new Option(p.name+(p.guess?" (manual pair)":"")+" · "+(i+1),p.key)));
    if(pairs.some(p=>p.key===value))port.value=value;
  }
  const say = (message, level = "") => { status.textContent = message; status.dataset.level = level; };
  const state = () => {
    connect.disabled = busy || !navigator.requestMIDIAccess || !window.isSecureContext;
    install.disabled = busy || !connected || !backup.checked;
    backup.disabled = busy;
    port.disabled = busy || !midi;
  };
  const disconnected = () => {
    if (busy) return; // loader intentionally disconnects/reconnects
    fillPorts();
    if(connected&&!access?.currentPair()) {
      connected = null; backup.checked = false;
      device.textContent = "FM1 disconnected. Reconnect before installing.";
    }
    state();
  };
  port.addEventListener("change", () => {
    connected=null;access=null;backup.checked=false;
    device.textContent="Port selection changed. Press Connect FM1.";state();
  });
  connect.addEventListener("click", async () => {
    if (busy) return;
    busy = true; connected = null; state();
    try {
      if (!midi) {
        midi = await navigator.requestMIDIAccess({sysex:true});
        if (!midi.sysexEnabled) throw new Error("SysEx permission is required.");
        midi.onstatechange = disconnected;
        fillPorts();
      }
      fillPorts();
      say("Reading device identity…");
      const result = await discover(midi,port.value);
      access = result.access;
      const id = result.id;
      port.value=result.pair.key;
      if (id.model === "FM-1") {
        const resident = await inspectResident(access);
        if (resident?.info && (resident.info.board !== "fm1" || resident.info.flashId === "B36014"))
          throw new Error("This resident reports an unsupported board or newer flash chip. Installation blocked.");
      }
      connected = id;
      device.textContent = "Connected · " + id.text + " · " + result.pair.name + (id.flash ? " · Flash " + id.flash.toString(16).toUpperCase().padStart(6,"0") : "");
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
          access.startUpdate();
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
      say("Verified: NEXUS OS 0.2 with SINE and KEYS. Test the HOME selector on your FM1.", "ok");
      device.textContent = "Connected · NEXUS OS 0.2";
    } catch(error) {
      say((writing ? "Update not fully confirmed. " : "") + (error.message || String(error)) +
        (writing ? " Check the FM1 screen and recovery guide before retrying." : ""), "error");
    } finally { writing = false; connected = null; busy = false; backup.checked = false; fillPorts(); state(); }
  });
  window.addEventListener("beforeunload", event => { if (writing) {event.preventDefault(); event.returnValue = "";} });
  if (!navigator.requestMIDIAccess || !window.isSecureContext) say("Web MIDI SysEx requires secure HTTPS and desktop Chrome or Edge.", "error");
  state();
}
if (typeof document !== "undefined") bind();

