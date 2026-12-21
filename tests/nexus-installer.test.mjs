import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";
import { PACKAGE, isSupportedIdentity, midiPairs, scopedAccess, discover, identify, validateFirmware, verifiedResident } from "../site/fm1-installer.js";
const path = process.env.NEXUS_PACKAGE_PATH || "preview-site/firmware/nexus-os-fm1-NX02-P4.fwsc";
const raw = new Uint8Array(readFileSync(path));

test("verified built FM1 preview has expected identity, loader and CRCs", async () => {
  const pkg = await validateFirmware(raw);
  assert.equal(pkg.product, PACKAGE.product);
  assert.equal(pkg.image.length, raw.length - 20);
});
test("wrong size or a changed byte blocks package", async () => {
  await assert.rejects(validateFirmware(raw.subarray(1)));
  const corrupt = raw.slice();
  corrupt[5000] ^= 1;
  await assert.rejects(validateFirmware(corrupt), /SHA-256/);
});
test("reject wrong keyboard and unrelated recovery loader", () => {
  assert(isSupportedIdentity({model:"FM-1",text:"FM-1_015"}));
  assert(isSupportedIdentity({model:"ota-FM-1",text:"ota-FM-1_921"}));
  assert(!isSupportedIdentity({model:"SMK-37 Pro",text:"SMK-37 Pro_921"}));
  assert(!isSupportedIdentity({model:"ota-FM-1",text:"ota-FM-1_947"}));
});
// Exercise the actual read-only handshake path using Web MIDI-compatible fakes.
import { pack7, parseIdentity } from "../site/vendor/fm1-dock/install/fm1ota.js";
const ID_QUERY=[240,0,50,69,0,0,0,64,127,247];
function packet(identity, flash=0) {
  const bytes=new Uint8Array(34);
  bytes.set([0,0x59,0x11],0);bytes.set(new TextEncoder().encode(identity),6);
  if(flash){bytes[30]=flash>>>16;bytes[31]=flash>>>8;bytes[32]=flash;}
  return Uint8Array.from([0xF0,...pack7(bytes),0xF7]);
}
function addPair(midi,name,stem,identity,flash=0) {
  const requests=[], input={id:stem+"i",name,state:"connected",open:async()=>{},onmidimessage:null};
  const output={id:stem+"o",name,state:"connected",open:async()=>{},send(msg){
    requests.push([...msg]);assert.deepEqual([...msg],ID_QUERY);
    queueMicrotask(()=>input.onmidimessage?.({data:packet(identity,flash)}));
  }};
  midi.inputs.set(input.id,input);midi.outputs.set(output.id,output);
  return {input,output,requests};
}
const emptyMidi=()=>({inputs:new Map(),outputs:new Map()});
test("optional trailing JEDEC bytes do not corrupt the FM1 identity",()=>{
  const id=parseIdentity(packet("FM-1_947",0x856014));
  assert.equal(id.text,"FM-1_947");assert.equal(id.flash,0x856014);
});
test("single unfamiliar port automatically probes actual FM1 identity", async()=>{
  const midi=emptyMidi(), fm=addPair(midi,"Unknown controller","fm","FM-1_947",0x856014);
  const found=await discover(midi);
  assert.equal(found.id.text,"FM-1_947");assert.equal(found.id.flash,0x856014);
  assert.equal(found.access.inputs.size,1);assert.equal(fm.requests.length,1);
});
test("manual pair supports unusual names without writing to unrelated hardware",async()=>{
  const midi=emptyMidi(), fm=addPair(midi,"Instrument A","fm","FM-1_947");
  const unrelated=addPair(midi,"Instrument B","other","SMK-37 Pro_921");
  const pair=midiPairs(midi).find(p=>p.input===fm.input&&p.output===fm.output);
  const found=await discover(midi,pair.key);
  assert.equal(found.id.text,"FM-1_947");assert.equal(unrelated.requests.length,0);
  assert.equal(found.access.outputs.get(fm.output.id),fm.output);
});
test("automatic discovery finds InfeKt descriptor among unrelated ports",async()=>{
  const midi=emptyMidi(), fm=addPair(midi,"InfeKt","fm","FM-1_947");
  const unrelated=addPair(midi,"Instrument B","other","SMK-37 Pro_921");
  const found=await discover(midi);
  assert.equal(found.pair.input,fm.input);assert.equal(unrelated.requests.length,0);
});
test("re-enumeration follows one new pair only after consent",()=>{
  const midi=emptyMidi(), fm=addPair(midi,"InfeKt","fm","FM-1_947");
  const other=addPair(midi,"Other","other","SMK-37 Pro_921");
  const scope=scopedAccess(midi,fm);
  midi.inputs.delete(fm.input.id);midi.outputs.delete(fm.output.id);
  const loader=addPair(midi,"Update","loader","ota-FM-1_921");
  assert.equal(scope.inputs.size,0);
  scope.startUpdate();assert.equal(scope.inputs.get(loader.input.id),loader.input);
  assert.equal(scope.outputs.has(other.output.id),false);
  addPair(midi,"Unexpected","unknown","FM-1_016");
  assert.equal(scope.inputs.size,0);
});
test("SMK, newer flash and FM1 Open are blocked even if MIDI identity replies",async()=>{
  for(const [identity,flash] of [["SMK-37 Pro_921",0],["FM-1_947",0xB36014],["FM1_OFFICIAL_OPEN",0],["FM-1_8000014",0],["ota-FM-1_947",0]]) {
    const midi=emptyMidi();addPair(midi,"FM-1","fm",identity,flash);
    await assert.rejects(discover(midi),/Unsupported|newer flash/);
  }
});
test("shared firmware ID is not sufficient proof of successful install", () => {
  const resident = {info:{board:"fm1",version:"NEXUS OS 0.2"},hello:{abi:2},modules:[{name:"SINE",state:"ok"},{name:"KEYS",state:"ok"}]};
  assert(verifiedResident(resident));
  assert(!verifiedResident({...resident,info:{...resident.info,version:"fm1-dock"}}));
  assert(!verifiedResident({...resident,modules:resident.modules.slice(0,1)}));
  assert(!verifiedResident({...resident,hello:{abi:99}}));
});

